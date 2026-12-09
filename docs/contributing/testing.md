# Test NGIN

Choose the narrowest check that covers the change.

## CLI

```bash
cmake --build build/dev --target NGINCliTests
./build/dev/Tools/NGIN.CLI/tests/NGINCliTests
```

On Windows, use `NGINCliTests.exe`.

When the manifest specification changes, build the `ngin_manifest_schema_generator`
target and run it with `Tools/NGIN.VSCode/schemas` as its output directory.
The CLI tests compare the shipped XSDs and editor metadata with the generator.

CI and CLI packaging also build every project kind in every supported layout,
compare the preview with the files written, and compile a separate consumer
of each library header. Run this check against a specific CLI binary with:

```bash
python3 Tools/NGIN.CLI/tests/test_scaffolds.py build/dev/Tools/NGIN.CLI/ngin
```

The consumer workflow exercises a diamond of native libraries, a host analyzer,
locked builds, CLI edits, effective selection, benchmark repetitions, and the
contents of a published ZIP. It verifies pins across a catalog upgrade,
cross-project explanations and definitions, and an independent application
built from an extracted static library with public and private dependencies.
It also builds both lock profiles in opposite orders, updates one profile,
checks additive source membership, and checks the staged layout after a
removal and a failed replacement. SDK consumers exercise exact and explicitly
widened binary dependency constraints. The cross-build case needs `clang++`
with an ELF target backend. It counts generator invocations after tool and
option edits, checks declared input and output roles, and inspects the target
architecture in the archive.
Run it from the checkout with

```bash
python3 Tools/NGIN.CLI/tests/test_consumer_workflow.py build/dev/Tools/NGIN.CLI/ngin
```

## Workspace flow

```bash
cmake --build build/dev --target ngin.workflow ngin.test-binaries
ctest --test-dir build/dev --output-on-failure
```

## NGIN.Core

```bash
cmake -S Packages/NGIN.Core -B build/ngin-core-ci \
  -DNGIN_CORE_BUILD_TESTS=ON \
  -DNGIN_CORE_BUILD_EXAMPLES=OFF
cmake --build build/ngin-core-ci --config Release --target NGINCoreTests
ctest --test-dir build/ngin-core-ci --output-on-failure -C Release
```

Individual libraries document their own targets. Documentation-only changes do
not require a C++ build; check links, examples, terminology, and command names
instead.
