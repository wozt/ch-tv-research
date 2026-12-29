"""Stage a new private release via tvctl. Never replace live boot/input files."""
import hashlib
from pathlib import Path
import secrets
import subprocess
import sys
import tarfile
import tempfile


HERE = Path(__file__).resolve().parent
BUILD = HERE.parents[1] / "buildenv/pso"
HOME = "/home/chiq"
LIB = HOME + "/lib/pso-menu"


def ctl(*args):
    subprocess.run([sys.executable, HERE.parent / "tvtool/tvctl.py", *args], check=True)


def package(out):
    def permissions(entry):
        if not (entry.isfile() or entry.isdir()):
            raise ValueError(entry.name)
        entry.uid = entry.gid = 0
        entry.uname = entry.gname = "root"
        entry.mode = 0o755 if entry.isdir() or entry.name.startswith("bin/") else 0o644
        return entry

    with tarfile.open(out, "w:gz", format=tarfile.USTAR_FORMAT) as tar:
        for name in ("dfb2i", "pso-menu", "pso-supervisor"):
            tar.add(BUILD / "tv/bin" / name, "bin/" + name, filter=permissions)
        tar.add(HERE / "config.json", "example.json", filter=permissions)
        assets = BUILD / "tv/lib/pso-menu/current"
        for child in sorted(assets.iterdir()):
            tar.add(child, child.name, filter=permissions)
        for name, path in {
            "jansson": "jansson-2.14/LICENSE",
            "SDL2": "SDL2-2.32.4/LICENSE.txt",
            "SDL2_ttf": "SDL2_ttf-2.24.0/LICENSE.txt",
            "FreeType": "SDL2_ttf-2.24.0/external/freetype/docs/FTL.TXT",
        }.items():
            tar.add(BUILD / path, "licenses/" + name + ".txt", filter=permissions)


def activate(release, first_install=False):
    if first_install:
        script = f"""set -e
cd {HOME}
for item in bin/pso-supervisor bin/pso-menu bin/dfb2i {LIB}/current; do
  if test -e "$item" || test -L "$item"; then echo "Already installed: $item"; exit 1; fi
done
mkdir -p bin {LIB}
ln -s {release} {LIB}/current
for item in dfb2i pso-menu pso-supervisor; do
  ln -f {LIB}/current/bin/"$item" bin/"$item"
done
echo "Installed offline. Remote bindings unchanged."
"""
    else:
        script = f"""set -e
cd {HOME}
test -d {release}
if pidof pso-menu pso-supervisor; then echo "PSO session active"; exit 3; fi
ln -sfn {release} {LIB}/current
for item in dfb2i pso-menu pso-supervisor; do
  ln -f {LIB}/current/bin/"$item" bin/"$item"
done
echo "Activated {release}. Remote bindings unchanged."
"""
    ctl("exec", script)


def stage(first_install=False, switch=False):
    release = LIB + "/releases/" + secrets.token_hex(8)
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        archive = Path(tmp) / "release.tar.gz"
        package(archive)
        digest = hashlib.md5(archive.read_bytes(), usedforsecurity=False).hexdigest()
        ctl("exec", f"""set -e
grep -q ' /home ext4 rw' /proc/mounts
umask 022
mkdir -p {LIB}/releases {HOME}/bin {HOME}/pso-menu
mkdir -m 700 {release}""")
        ctl("put", archive, release + "/release.tar.gz")
        ctl("exec", f"""set -e
cd {release}
md5sum release.tar.gz | grep -q '^{digest} '
gzip -dc release.tar.gz | tar xf -
chmod 755 bin/*
chmod 600 example.json
./bin/pso-supervisor example.json --check
for bin in bin/dfb2i bin/pso-menu; do
  LD_LIBRARY_PATH=/mslib:/mslib/utopia:/config /lib/ld-linux.so.3 --list "$bin"
done""")
    print("Staged:", release, flush=True)
    if first_install or switch:
        activate(release, first_install)


if __name__ == "__main__":
    args = set(sys.argv[1:])
    if not args <= {"--first-install", "--switch"}:
        raise SystemExit("Usage: stage.py [--first-install] [--switch]")
    stage("--first-install" in args, "--switch" in args)
