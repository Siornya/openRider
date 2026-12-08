"""Verify real editor requests share one project process and measure warm queries."""
import argparse
import json
import os
import subprocess
from pathlib import Path
from time import perf_counter

root = Path(__file__).resolve().parents[1]
cache = root / ".cache"
project = root / "fixture/Probe.uproject"
cpp = project.parent / "Source/Probe/ProbeActors.cpp"
cli = root / ("build/Release/openrider.exe" if os.name == "nt" else "build/openrider")
parser = argparse.ArgumentParser()
parser.add_argument("clangd", type=Path)
args = parser.parse_args()
command = [cli, "session", project, cache / "db", cache / "blueprints.json", args.clangd]
start = perf_counter()
with subprocess.Popen(command, text=True, encoding="utf-8", stdin=subprocess.PIPE, stdout=subprocess.PIPE) as core:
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

		location = dict(file="Source/Probe/ProbeActors.h", line=12, column=10)
		warm = []
		for i in range(4):
			begin = perf_counter()
			result = request("refs", **location)
			assert len(result["cppReferences"]) == 1 and len(result["blueprintCalls"]) == 2
			if i:
				warm.append(round(1000 * (perf_counter() - begin), 1))
		call = result["blueprintCalls"][0]
		key = {k: call[k] for k in ("asset", "graph", "node")}
		assert request("declaration", **key) == result["symbol"]["declarationRange"]
		at_member = dict(file="Source/Probe/ProbeActors.cpp", line=8, column=9)
		assert any("ApplyEffect" in c["label"] for c in request("completion", **at_member)["items"])
		assert request("definition", **at_member)
		original = cpp.read_text()
		changed = original.replace("Target.ApplyEffect();", "/* temporarily removed */")
		assert original != changed
		begin = perf_counter()
		request("change", file=str(cpp), version=2, text=changed)
		updated = request("refs", **location)
		edit_ms = round(1000 * (perf_counter() - begin), 1)
		assert not updated["cppReferences"] and len(updated["blueprintCalls"]) == 2
		request("change", file=str(cpp), version=2, text=original, error="version must increase")
		request("change", file=str(cpp), version=3, text=original)
		assert request("refs", **location) == result
		request("reloadIndex")
		assert request("status")["clangdPid"] == pid
		print(f"PASS shared clangd pid {pid}; ready {startup:.2f} s; warm refs {warm} ms; edit + refs {edit_ms} ms")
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
