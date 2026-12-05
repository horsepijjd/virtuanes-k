"""Package a native emulator build from this release checkout."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile


ROOT = Path(__file__).resolve().parent


def package(target, output):
    release = json.loads((ROOT / "release-files.json").read_text(encoding="utf-8"))
    version = release["version"]
    if os.environ.get("GITHUB_REF_TYPE") == "tag" and os.environ.get("GITHUB_REF_NAME") != f"v{version}":
        raise SystemExit(f"Expected release tag v{version}")
    base = f"{release['name']}-v{version}-{target}"
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp) / base
        folder.mkdir()
        (folder / "BUILD-INFO.txt").write_text(
            f"Source revision: {revision}\nTarget: {target}\n", encoding="utf-8")
        for asset, source in (release["docs"] | release["targets"][target]).items():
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
