"""Measure three fresh CLI queries on macOS with the current OS file cache."""
import argparse
import json
import subprocess
import sys
import time
from pathlib import Path

from probe_locations import marked_member

parser = argparse.ArgumentParser()
parser.add_argument("clangd", type=Path)
args = parser.parse_args()
if sys.platform != "darwin":
	parser.error("this RSS sampler uses macOS ps")
root = Path(__file__).resolve().parents[1]
cache = root / ".cache"
cursor = marked_member(root / "fixture/Source/Probe/ProbeActors.cpp", "target-call").cursor
command = [root / "build/openrider", "refs", root / "fixture/Probe.uproject", cache / "db",
	cache / "blueprints.json", args.clangd, cursor["file"], str(cursor["line"]), str(cursor["column"])]
results = []
for iteration in range(3):
	start = time.monotonic()
	peak_kib = 0
	with subprocess.Popen(command, stdout=subprocess.DEVNULL) as process:
		while process.poll() is None:
			out = subprocess.check_output(["ps", "-axo", "pid=,ppid=,rss="], text=True)
			rows = [tuple(map(int, line.split())) for line in out.splitlines() if line.strip()]
			pids = {process.pid}
			while children := {pid for pid, parent, _ in rows if parent in pids} - pids:
				pids.update(children)
			peak_kib = max(peak_kib, sum(rss for pid, _, rss in rows if pid in pids))
			time.sleep(0.1)
		if process.returncode:
			raise SystemExit(process.returncode)
	results.append(dict(seconds=round(time.monotonic() - start, 2), peak_tree_rss_mib=round(peak_kib / 1024, 1)))
print(json.dumps(results, indent="\t"))
