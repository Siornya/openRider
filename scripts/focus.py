"""Open one returned blueprint call in a dedicated UE session and verify actual selection."""
import argparse
import json
import re
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory

parser = argparse.ArgumentParser()
parser.add_argument("editor", type=Path)
parser.add_argument("project", type=Path)
parser.add_argument("result", type=Path)
parser.add_argument("row", type=int, help="one-based blueprint result")
parser.add_argument("--verify", action="store_true", help="close the dedicated session after checking selection")
args = parser.parse_args()
result = json.loads(args.result.read_text())
if result.get("blueprintError"):
	parser.error(result["blueprintError"])
calls = result["blueprintCalls"]
if not 1 <= args.row <= len(calls):
	parser.error("row outside blueprintCalls")
call = calls[args.row - 1]
asset = call["asset"]
if not re.fullmatch(r"/[\w/]+\.\w+", asset) or not all(re.fullmatch(r"[0-9A-Fa-f]{32}", call[k]) for k in ("graph", "node")):
	parser.error("unsupported asset or GUID in query output")
command = "OpenRider.Focus " + " ".join(call[k] for k in ("asset", "graph", "node"))
argv = [str(args.editor.resolve()), str(args.project.resolve()), "-NoMCP", "-nosplash", "-ExecCmds=" + command]
if args.verify:
	with TemporaryDirectory() as tmp:
		log = Path(tmp) / "focus.log"
		with subprocess.Popen(argv + ["-unattended", "-nosound", "-abslog=" + str(log), "-OpenRiderVerifyFocus"]) as editor:
			try:
				editor.wait(timeout=150)
			except subprocess.TimeoutExpired:
				editor.terminate()
				editor.wait(timeout=20)
				raise SystemExit("editor timed out before selection was verified")
		marker = "OpenRider focused " + asset + " " + call["node"]
		if editor.returncode or marker not in log.read_text(errors="replace"):
			raise SystemExit("editor did not confirm graph and selected node")
		print(marker)
else:
	subprocess.Popen(argv)
