"""Exercise the compiled CLI with real clangd, the UBT database and saved UE assets."""
import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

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

def check(condition, message):
	if not condition:
		raise AssertionError(message)
	print("PASS", message, flush=True)

def at(location, path, line):
	return location["uri"] == path.as_uri() and location["range"]["start"]["line"] + 1 == line

for file, line, column, owner, labels, decl_line in [
	(cpp, 8, 10, "ProbeTarget", ["A", "B"], 12),
	(header, 12, 10, "ProbeTarget", ["A", "B"], 12),
	(header, 21, 10, "ProbeOther", ["D"], 21),
]:
	result = run("refs", file, line, column)
	check(result["owner"] == "/Script/Probe." + owner and at(result["symbol"]["declarationRange"], header, decl_line),
		f"{file.name}:{line} resolves to {owner} declaration")
	refs = result["cppReferences"] or []
	check((len(refs) == 1 and at(refs[0], cpp, 8)) if owner == "ProbeTarget" else not refs,
		f"{owner} C++ reference locations")
	calls = result["blueprintCalls"]
	check(sorted(c["asset"] for c in calls) == sorted(f"/Game/ProbeFixtures/BP_{v}.BP_{v}" for v in labels),
		f"{owner} blueprint calls {labels}")
	if file == cpp:
		(cache / "refs.json").write_text(json.dumps(result, indent="\t") + "\n")
	if file == header:
		for call in calls:
			location = run("declaration", call["asset"], call["graph"], call["node"])
			check(at(location, header, decl_line), call["asset"] + " resolves back to its own C++ declaration")

run("declaration", "missing", "missing", "missing", expected_error="unknown blueprint node")
check(True, "unknown node is an error")
with tempfile.TemporaryDirectory(dir=cache) as scratch:
	directory = Path(scratch)
	run("refs", header, 12, 10, snapshot=directory / "absent", expected_error="cannot read")
	check(True, "unscanned project is an error")
	with tempfile.NamedTemporaryFile(dir=project.parent / "Content", suffix=".uasset", delete=False) as added:
		added.write(b"stale-index-test")
	try:
		run("refs", header, 12, 10, expected_error="stale blueprint index")
	finally:
		Path(added.name).unlink()
	check(True, "new asset invalidates the saved index")
	inputs = json.loads((cache / "db/inputs.json").read_text())
	original_db = cache / "db/compile_commands.json"
	test_db = directory / "compile_commands.json"
	inputs[str(test_db)] = inputs.pop(str(original_db))
	test_db.write_text("[]")
	(directory / "inputs.json").write_text(json.dumps(inputs))
	run("refs", header, 12, 10, db=directory, expected_error="stale compilation database")
	check(True, "changed compile commands are rejected")
subprocess.run([str(cli.with_name("check_clangd" + cli.suffix)), str(args.clangd),
	str(cache / "db"), str(project)], check=True, timeout=90)
subprocess.run([sys.executable, str(root / "scripts/verify_session.py"), str(args.clangd)], check=True, timeout=120)
