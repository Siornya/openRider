"""Build the disposable fixture and CLI, then scan real saved Blueprint assets."""
import argparse
import platform
import subprocess
import sys
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument("engine", type=Path, help="UE installation root containing Engine/")
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
project = root / "fixture/Probe.uproject"
engine = args.engine.resolve() / "Engine"
host = {"Darwin": "Mac", "Windows": "Win64"}.get(platform.system())
if not host:
	parser.error("the prototype targets Windows and macOS")
ubt = engine / "Build/BatchFiles" / ("Mac/Build.sh" if host == "Mac" else "Build.bat")
editor = engine / "Binaries" / host / ("UnrealEditor-Cmd" if host == "Mac" else "UnrealEditor-Cmd.exe")
if not ubt.is_file() or not editor.is_file():
	parser.error("missing Unreal Engine build tools or editor under " + str(engine))
cache = root / ".cache"
original = cache / "ubt-db"
original.mkdir(parents=True, exist_ok=True)

def run(name, command):
	log = cache / (name + ".log")
	print(name, flush=True)
	with log.open("w") as output:
		result = subprocess.run([str(x) for x in command], cwd=root, stdout=output, stderr=subprocess.STDOUT)
	if result.returncode:
		raise SystemExit(f"{name} failed ({result.returncode}); inspect {log}")

boost = engine / "Source/ThirdParty/Boost/Deploy/boost-1.88.0/include"
run("configure", ["cmake", "-S", root, "-B", root / "build", "-DCMAKE_BUILD_TYPE=Release", "-DBOOST_HEADERS=" + str(boost)])
run("core-build", ["cmake", "--build", root / "build", "--config", "Release", "--parallel", "4"])
target = [ubt, "ProbeEditor", host, "Development", project]
run("ubt", [*target, "-WaitMutex", "-NoHotReloadFromIDE"])
run("database", [*target, "-Mode=GenerateClangDatabase", "-DisableUnity",
	"-Filter=" + (project.parent / "Source/Probe").as_posix() + "/...", "-OutputDir=" + str(original)])
run("prepare-db", [sys.executable, root / "scripts/prepare_db.py", project, original / "compile_commands.json", cache / "db"])
commandlet = [editor, project, "-run=ProbeIndex", "-nullrhi", "-nosound", "-unattended", "-NoMCP"]
fixtures = project.parent / "Content/ProbeFixtures"
expected = [fixtures / f"BP_{name}.uasset" for name in "ABCD"]
if not all(file.is_file() for file in expected):
	run("create", [*commandlet, "-CreateFixtures"])
# Only publish an index from a successful export; retain the prior file on failure.
index = cache / "blueprints.tmp.json"
run("index", [*commandlet, "-Output=" + str(index)])
index.replace(cache / "blueprints.json")
print("Ready. Run scripts/verify.py with your clangd executable.")
