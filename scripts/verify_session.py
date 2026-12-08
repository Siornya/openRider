"""Exercise navigation and unsaved edits in a single real project session."""
import argparse
import json
import os
import shutil
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory
from time import perf_counter

from probe_locations import marked_member

root = Path(__file__).resolve().parents[1]
cache = root / ".cache"
project = root / "fixture/Probe.uproject"
cpp = project.parent / "Source/Probe/ProbeActors.cpp"
cli = root / ("build/Release/openrider.exe" if os.name == "nt" else "build/openrider")
parser = argparse.ArgumentParser()
parser.add_argument("clangd", type=Path)
args = parser.parse_args()
start = perf_counter()
with TemporaryDirectory() as scratch, subprocess.Popen(
	[cli, "session", project, cache / "db", Path(scratch) / "blueprints.json", args.clangd],
	text=True, encoding="utf-8", stdin=subprocess.PIPE, stdout=subprocess.PIPE,
) as core:
	try:
		ready = json.loads(core.stdout.readline())
		startup = perf_counter() - start
		if ready["event"] != "ready":
			raise AssertionError(ready)
		pid = ready["clangdPid"]
		sequence = 0

		def request(method, *, error=None, **params):
			global sequence
			sequence += 1
			core.stdin.write(json.dumps(dict(id=sequence, method=method, **params)) + "\n")
			core.stdin.flush()
			reply = json.loads(core.stdout.readline())
			assert reply["id"] == sequence, reply
			if error:
				assert error in reply.get("error", ""), reply
				return
			return reply["result"]

		declaration = marked_member(cpp.with_suffix(".h"), "target-declaration")
		call_site = marked_member(cpp, "target-call")
		partial = request("refs", **declaration.cursor)
		assert partial["cppReferences"] == [call_site.location] and partial["blueprintStatus"] == "notScanned"
		shutil.copyfile(cache / "blueprints.json", Path(scratch) / "blueprints.json")
		request("reloadIndex")

		# Add ordinary C++ symbols only to the editor buffer in this session.
		module = cpp.with_name("Probe.cpp")
		source = module.read_text(encoding="utf-8") + """
struct FResearch { static int Cost /* @cost */() { return 1; } };
int Study /* @study */() {
	auto fn = &FResearch::Cost /* @address */;
	return fn() + FResearch::Cost /* @call */();
}
"""
		request("change", file=str(module), version=2, text=source)
		cost = request("refs", **marked_member(module, "cost", source).cursor)
		expected = [marked_member(module, role, source).location for role in ("address", "call")]
		assert len(cost["cppReferences"]) == len(expected) and all(ref in cost["cppReferences"] for ref in expected)
		assert cost["owner"] is None and cost["blueprintStatus"] == "notApplicable" and not cost["blueprintCalls"]
		unused = request("refs", **marked_member(module, "study", source).cursor)
		assert unused["cppReferences"] == [] and unused["blueprintStatus"] == "notApplicable"
		print("PASS ordinary C++ calls, address-taking and unused functions")
		other = marked_member(cpp.with_suffix(".h"), "other-declaration")
		result = request("refs", **other.cursor)
		assert result["owner"] == "/Script/Probe.ProbeOther" and not result["cppReferences"]
		assert result["symbol"]["declarationRange"] == other.location
		assert [c["asset"] for c in result["blueprintCalls"]] == ["/Game/ProbeFixtures/BP_D.BP_D"]
		call = result["blueprintCalls"][0]
		key = {k: call[k] for k in ("asset", "graph", "node")}
		request("declaration", **dict(key, node="missing"), error="unknown blueprint node")

		# Removing and restoring a header member must change navigation in this live session.
		renamed = other.source[:other.start] + "RenamedEffect" + other.source[other.end:]
		request("change", file=str(other.path), version=2, text=renamed)
		request("declaration", **key, error="unresolved")
		request("change", file=str(other.path), version=3, text=other.source)
		assert request("declaration", **key) == other.location
		print("PASS blueprint D follows its own class and observes unsaved header edits")
		assert any("ApplyEffect" in c["label"] for c in request("completion", **call_site.cursor)["items"])
		print("PASS UE member completion")
		definition = marked_member(cpp, "target-definition")
		assert definition.location in request("definition", **call_site.cursor)
		original = call_site.source
		changed = original[:call_site.start] + "GetName" + original[call_site.end:]
		begin = perf_counter()
		request("change", file=str(cpp), version=2, text=changed)
		updated = request("refs", **declaration.cursor)
		edit_ms = round(1000 * (perf_counter() - begin), 1)
		assert not updated["cppReferences"]
		assert sorted(c["asset"] for c in updated["blueprintCalls"]) == ["/Game/ProbeFixtures/BP_A.BP_A", "/Game/ProbeFixtures/BP_B.BP_B"]
		request("change", file=str(cpp), version=2, text=original, error="version must increase")
		# Restore the call at a different line and UTF-16 column in the editor buffer.
		reformatted = original[:call_site.start] + "\n\t/* 🎮 */ " + original[call_site.start:]
		request("change", file=str(cpp), version=3, text=reformatted)
		moved_call = marked_member(cpp, "target-call", reformatted)
		restored = request("refs", **moved_call.cursor)
		assert restored["symbol"]["declarationRange"] == declaration.location
		assert restored["cppReferences"] == [moved_call.location]
		print("PASS source layout changes preserve references and navigation")
		assert request("status")["clangdPid"] == pid
		print(f"PASS shared clangd pid {pid}; ready {startup:.2f} s; edit + refs {edit_ms} ms")
		request("close")
		assert core.wait(timeout=15) == 0
		if os.name == "posix":
			try:
				os.kill(pid, 0)
			except ProcessLookupError:
				pass
			else:
				raise AssertionError(f"clangd {pid} still alive")
		print("PASS project close reaps language server")
	finally:
		core.stdin.close()
		if core.poll() is None:
			core.wait(timeout=15)
