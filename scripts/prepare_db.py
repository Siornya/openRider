"""Scope the UBT database to project Source files; retain UBT's original command lines."""
import argparse
import json
import re
import zlib
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument("project", type=Path)
parser.add_argument("ubt_database", type=Path)
parser.add_argument("destination", type=Path)
args = parser.parse_args()
root = args.project.resolve().parent
original = args.ubt_database.resolve()
out = args.destination.resolve()
if out == original.parent:
	parser.error("choose a separate destination for the derived database")
rows = []
inputs = {args.project.resolve(), original, *(root / "Source").rglob("*.cs")}
for row in json.loads(original.read_text(encoding="utf-8-sig")):
	source = (Path(row["directory"]) / row["file"]).resolve()
	if (root / "Source") not in source.parents:
		continue
	rows.append(row)
	for match in re.finditer(r'@(?:"([^"]+)"|([^\s"]+))', row["command"]):
		response = (Path(row["directory"]) / (match[1] or match[2])).resolve()
		inputs.add(response)
if not rows:
	parser.error("no project Source entries; generate the Editor database with unity disabled")
out.mkdir(parents=True, exist_ok=True)
database = out / "compile_commands.json"
database.write_text(json.dumps(rows, indent="\t") + "\n")
inputs.add(database)
stamp = {str(path): zlib.crc32(path.read_bytes()) for path in sorted(inputs)}
(out / "inputs.json").write_text(json.dumps(stamp, indent="\t") + "\n")
print(f"{len(rows)} project translation units")
