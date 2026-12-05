"""Package Recorder for both MPC architectures and check the catalogue zips."""

import json
import os
from pathlib import Path
import re
import subprocess
import sys
from zipfile import BadZipFile

open_mpc = os.environ.get("OPEN_MPC") or os.environ.get("MPC_VST")
if not open_mpc:
    raise SystemExit("Set OPEN_MPC or MPC_VST to the Open MPC checkout")
OPEN_MPC_TOOLS = Path(open_mpc) / "tools"
REPO = "stampman3000-jpg/mpc-recorder"
sys.path.insert(0, str(OPEN_MPC_TOOLS))
from catalog_check import check


def warn_about_doc_versions(version):
    versions = re.compile(
        r"(?:--version\s+v?|/releases/(?:tag|download)/v|`v|Recorder-)"
        r"(\d+\.\d+\.\d+)\b(?!\.\d)", re.IGNORECASE,
    )
    docs = (Path("README.md"), Path("AGENTS.md"), Path("INSTALL.md"), *sorted(Path("docs").rglob("*.md")))
    for doc in docs:
        if not doc.is_file():
            continue
        for line, content in enumerate(doc.read_text(encoding="utf-8").splitlines(), 1):
            for old_version in sorted(set(versions.findall(content)) - {version}):
                print(f"::warning file={doc},line={line}::Recorder documentation names {old_version}, current release is {version}")


def package_and_check(port, version, arch, so_dir):
    build = Path("vst/build")
    skin = build / "skin" / f"{port['vendor']} - VST - {port['name']}"
    subprocess.run(
        [sys.executable, str(OPEN_MPC_TOOLS / "release.py"),
         "--so", str(build / so_dir / port["so"]), "--skin", str(skin),
         "--entry", str(build / "pluginlist-entry.xml"), "--version", version,
         "--about", "Records the MPC master bus to a stereo WAV in 24, 16, or 8 bits.",
         "--repo", REPO, "--license", "GPL-3.0-only", "--id", "recorder", "-o", "dist"],
        check=True,
    )
    path = Path("dist") / f"Recorder-{version}-mpc-{arch}.zip"
    try:
        errors, warnings, release = check(
            path, catalog=True, expect_id="recorder", expect_repo=REPO, require_portable=True,
        )
    except (OSError, BadZipFile) as error:
        raise SystemExit(f"{path}: {error}") from error
    for warning in warnings:
        print(f"::warning file={path}::{warning}")
    if errors:
        raise SystemExit(f"{path}: " + "\n".join(errors))
    manifest = release["manifest"]
    if (manifest["version"], manifest["arch"]) != (version, arch):
        raise SystemExit(f"{path}: expected version {version} and architecture {arch}")
    print(f"OK: {path.name}")


if __name__ == "__main__":
    port = json.loads(Path("vst/vst.json").read_text(encoding="utf-8"))
    major, remainder = divmod(port["version"], 1000)
    minor, patch = divmod(remainder, 100)
    version = f"{major}.{minor}.{patch}"
    package_and_check(port, version, "armv7", "")
    package_and_check(port, version, "aarch64", "aarch64")
    warn_about_doc_versions(version)
