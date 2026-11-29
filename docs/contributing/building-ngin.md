# Build NGIN

NGIN uses CMake presets for repository development.

## Requirements

- Git and initialized submodules
- CMake 3.25 or newer
- Ninja
- a C++23-capable compiler

Reflection metadata generation has no additional compiler-library dependency;
it preprocesses annotated headers with the target's selected C++ compiler.

## Submodules

To check out the dependency commits recorded by this repository:

```bash
git submodule update --init --recursive
```

This normally leaves submodules with a detached HEAD, which is expected for
pinned dependency checkouts. To develop on the first-party libraries or update
them to the latest `main`, start with clean submodule working trees and run:

```bash
git submodule foreach 'git switch main'
git submodule update --remote --merge
```

The first-party submodules explicitly select `main` in `.gitmodules`.
`--remote` fetches that branch instead of using the recorded dependency commit;
`--merge` keeps the current branch attached. Review and test dependency updates,
then commit the changed submodule pointers in this repository. Commit any library
source changes inside the corresponding submodule first.

## Configure and build

```bash
cmake --preset dev
cmake --build build/dev
```

Build only the CLI while working on project-system code:

```bash
cmake --build build/dev --target ngin_cli
```

Do not edit anything under `build/`; it is generated output.

## CLI distributions

CI checks run on relevant pull requests to `main`. Pushing a version tag such
as `v0.1.0` releases the CLI and deploys the documentation. The tagged commit
must be in the history of `main`, and the version must match the CLI manifest
and root CMake project.

Run `python Tools/scripts/package_cli.py release` to produce the host archive
and installer in `dist/`. For a bundled distribution, run
`Tools/scripts/fetch-bundled-tools.sh` first, then use the `release-bundled`
profile. The installed bundled CLI selects the CMake and Ninja shipped beside it.
Linux packaging needs dpkg tools. Windows installers require CMake 3.30 or
newer, WiX 4, and its matching WixToolset.UI.wixext extension.

The bootstrap CLI resolves the release profile and output names from the
workspace and CLI project manifests. The native install recipe supplies the
platform-specific package layout and Windows PATH registration. To check the
release targets without building packages, pass `--check <path-to-ngin>`.

## Repository boundaries

- CLI and manifest behavior: `Tools/NGIN.CLI/`
- Package exposure and build integration: `Packages/*/*.nginpkg`
- Optional hosted runtime: `Packages/NGIN.Core/`
- First-party libraries: `Dependencies/NGIN/`
- Runnable behavior examples: `Examples/`

Read the nearest `AGENTS.md` before changing a subtree. The root
[`AGENTS.md`](../../AGENTS.md) contains the contribution and verification rules
for AI-assisted work.
