"""Build the native CLI distribution described by its resolved publish targets."""

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[2]
PROJECT = ROOT / "Tools/NGIN.CLI/NGIN.CLI.nginproj"
FORMATS = {"linux": {"tgz": "TGZ", "deb": "DEB"}, "windows": {"zip": "ZIP", "msi": "WIX"}}


def release_outputs(cli, profile, platforms):
    graph = json.loads(subprocess.check_output(
        [cli, "graph", "--project", PROJECT, "--profile", profile, "--format", "json"], cwd=ROOT
    ))
    bundled = profile == "release-bundled"
    option = next(o for o in graph["options"] if o["name"] == "BundledTools")
    if json.loads(option["value"])["value"] != bundled or graph["selection"]["configuration"] != "Release":
        raise ValueError(f"{profile} does not select the expected CLI release configuration")

    targets = {target["name"]: target for target in graph["publishes"]}
    outputs = []
    for platform in platforms:
        for fmt, generator in FORMATS[platform].items():
            name = f"{platform}-{fmt}" + ("-bundled" if bundled else "")
            target = targets[name]
            filename = target["output"].replace("${project.version}", graph["product"]["version"])
            output = ROOT / filename
            kind = "Installer" if fmt in ("deb", "msi") else "Archive"
            if (target["format"] != fmt or target["outputKind"] != kind
                    or output.parent != ROOT / "dist" or output.suffix != "." + fmt
                    or "${" in filename):
                raise ValueError(f"Invalid CLI distribution target {name}: {target}")
            outputs.append((generator, output))
    return outputs


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", choices=["release", "release-bundled"])
    parser.add_argument("--check", metavar="CLI", type=Path,
                        help="resolve all release targets using an existing CLI and exit")
    args = parser.parse_args()
    if args.check:
        release_outputs(args.check.resolve(), args.profile, FORMATS)
        return

    platform = {"win32": "windows", "linux": "linux"}[sys.platform]
    build = ROOT / "build" / args.profile
    subprocess.run(["cmake", "--preset", args.profile], cwd=ROOT, check=True)
    subprocess.run(["cmake", "--build", "--preset", args.profile], cwd=ROOT, check=True)
    cli = build / "Tools/NGIN.CLI" / ("ngin.exe" if os.name == "nt" else "ngin")
    for generator, output in release_outputs(cli, args.profile, [platform]):
        options = {"CPACK_PACKAGE_FILE_NAME": output.stem}
        if generator == "TGZ":
            options["CPACK_ARCHIVE_FILE_EXTENSION"] = ".tgz"
            options["CPACK_PACKAGING_INSTALL_PREFIX"] = "/"
        elif generator == "ZIP":
            options["CPACK_INCLUDE_TOPLEVEL_DIRECTORY"] = "OFF"
        cmd = ["cpack", "--config", build / "CPackConfig.cmake", "-G", generator, "-B", output.parent]
        for key, value in options.items():
            cmd.extend(["-D", f"{key}={value}"])
        subprocess.run(cmd, cwd=build, check=True)
        if not output.is_file():
            raise FileNotFoundError(output)


if __name__ == "__main__":
    main()
