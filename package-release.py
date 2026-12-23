"""Package a native emulator build from this release checkout."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tarfile
import tempfile


ROOT = Path(__file__).resolve().parent


def pe_machine(path):
    with path.open("rb") as file:
        header = file.read(64)
        if len(header) == 64 and header[:2] == b"MZ":
            file.seek(struct.unpack_from("<I", header, 60)[0])
            signature = file.read(6)
            if len(signature) == 6 and signature[:4] == b"PE\0\0":
                return struct.unpack_from("<H", signature, 4)[0]
    raise SystemExit(f"Invalid Windows binary: {path}")


def package(target, output):
    release = json.loads((ROOT / "release-files.json").read_text(encoding="utf-8"))
    version = release["version"]
    if os.environ.get("GITHUB_REF_TYPE") == "tag" and os.environ.get("GITHUB_REF_NAME") != f"v{version}":
        raise SystemExit(f"Expected release tag v{version}")
    target_files = dict(release["targets"][target])
    # A target may list its own documents (8.3 names for the Win32s build) instead of the shared ones.
    docs = target_files.pop("_docs", release["docs"])
    files = {**docs, **target_files}
    for source in files.values():
        if not (ROOT / source).is_file():
            raise SystemExit(f"Missing release file: {source}")
    if target.startswith("windows"):
        machine = 0x8664 if target == "windows-x64" else 0x014C
        for name, source in files.items():
            if name.lower().endswith((".exe", ".dll")) and pe_machine(ROOT / source) != machine:
                raise SystemExit(f"{source} has the wrong architecture for {target}")
    base = f"{release['name']}-v{version}-{target}"
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    changes = subprocess.check_output(["git", "status", "--porcelain", "--untracked-files=no"], cwd=ROOT)
    build_info = f"Source revision: {revision}\n"
    if changes:
        build_info += "Source includes working tree changes\n"
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp) / base
        folder.mkdir()
        info_name = "BUILDINF.TXT" if target.endswith("win32s") else "BUILD-INFO.txt"   # 8.3 for Windows 3.1
        (folder / info_name).write_text(
            build_info + f"Target: {target}\n", encoding="utf-8")
        for asset, source in files.items():
            dest = folder / asset
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / source, dest)
        if target.startswith("windows"):
            archive = Path(shutil.make_archive(str(output / base), "zip", temp, base))
        else:
            archive = output / f"{base}.tar.gz"
            with tarfile.open(archive, "w:gz") as stream:
                stream.add(folder, arcname=base)
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    archive.with_name(archive.name + ".sha256").write_bytes(
        f"{digest}  {archive.name}\n".encode("ascii"))
    print(archive)


if __name__ == "__main__":
    manifest = json.loads((ROOT / "release-files.json").read_text(encoding="utf-8"))
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=manifest["targets"])
    parser.add_argument("--output", type=Path, default=ROOT / "dist")
    args = parser.parse_args()
    package(args.target, args.output.resolve())
