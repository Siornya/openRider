"""Exercise the compiled CLI with real clangd, the UBT database and saved UE assets."""
import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from probe_locations import marked_member

parser = argparse.ArgumentParser()
parser.add_argument("clangd", type=Path)
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
project = root / "fixture/Probe.uproject"
cache = root / ".cache"
cli = root / ("build/Release/openrider.exe" if os.name == "nt" else "build/openrider")
header = project.parent / "Source/Probe/ProbeActors.h"
cpp = header.with_suffix(".cpp")
index = cache / "blueprints.json"

def run(command, *params, expected_error=None, db=cache / "db", snapshot=index):
	child = subprocess.run([str(v) for v in (cli, command, project, db, snapshot, args.clangd, *params)],
		capture_output=True, text=True, timeout=90)
	if expected_error:
		if not child.returncode or expected_error not in child.stderr:
			raise AssertionError((child.returncode, child.stderr))
		return
	if child.returncode:
		raise RuntimeError(child.stderr)
	return json.loads(child.stdout)

call_site = marked_member(cpp, "target-call")
declaration = marked_member(header, "target-declaration")
cursor = call_site.cursor
query = ("refs", cpp, cursor["line"], cursor["column"])
result = run(*query)
assert result["owner"] == "/Script/Probe.ProbeTarget" and result["symbol"]["name"] == "ApplyEffect"
assert result["symbol"]["declarationRange"] == declaration.location
assert result["cppReferences"] == [call_site.location] and result["blueprintStatus"] == "ready"
calls = sorted(result["blueprintCalls"], key=lambda call: call["asset"])
assert [call["asset"] for call in calls] == [f"/Game/ProbeFixtures/BP_{name}.BP_{name}" for name in ("A", "B")]
call = calls[0]
assert run("declaration", call["asset"], call["graph"], call["node"]) == declaration.location
(cache / "refs.json").write_text(json.dumps(result, indent="\t") + "\n")
print("PASS CLI finds the source call and blueprints A/B and navigates back to the target", flush=True)

with tempfile.TemporaryDirectory(dir=cache) as scratch:
	directory = Path(scratch)

	with tempfile.NamedTemporaryFile(dir=project.parent / "Content", suffix=".uasset", delete=False) as added:
		added.write(b"stale-index-test")
	try:
		partial = run(*query)
		assert partial["cppReferences"] == [call_site.location] and partial["blueprintStatus"] == "stale"
		assert not partial["blueprintCalls"]
	finally:
		Path(added.name).unlink()
	inputs = json.loads((cache / "db/inputs.json").read_text())
	original_db = cache / "db/compile_commands.json"
	test_db = directory / "compile_commands.json"
	inputs[str(test_db)] = inputs.pop(str(original_db))
	test_db.write_text("[]")
	(directory / "inputs.json").write_text(json.dumps(inputs))
	run(*query, db=directory, expected_error="stale compilation database")
print("PASS stale blueprint assets preserve C++ results; stale compilation database is rejected", flush=True)
subprocess.run([sys.executable, str(root / "scripts/verify_session.py"), str(args.clangd)], check=True, timeout=120)
