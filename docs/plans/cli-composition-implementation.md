# CLI and manifest implementation plan

## Delivery sequence

1. Resolve selection and conditional dependencies once. Use the resulting selection for effective inspection and editor requests. Carry generator version constraints through host resolution.
2. Give each project reference a CMake target and a dependency visibility. Use one configure and build for a selected native product closure. Verify a three-library diamond and public header propagation.
3. Keep a complete lock for a project selection. Verify the exact instances used by each operation, and retain strict whole-lock verification for CI.
4. Derive semantic comparison and identity from the same graph fields. Keep diagnostic locations in the explanation view. Test environment edits and whitespace-only edits.
5. Validate authoring edits before replacing the document. Preserve unrelated requirements. Give commands explicit option sets and distinguish native platform selection from CMake build-target selection.
6. Give explicit source declarations predictable membership. Keep convention-only projects small. Execute benchmark warm-up and measured repetitions, then exercise publishing through a real archive.
7. Run the focused C++ suite and a public CLI consumer workflow. Inspect the linked executable and archive contents, and check schema and editor consumers after grammar changes.

## Delivered behavior and acceptance checks

| Surface | Acceptance check |
| --- | --- |
| Project linking | Build a diamond of static libraries. Both branches use the common library, and the executable can include its public header and call through both branches. A missing selected project or incompatible target package instances fail during graph resolution. |
| Selection and locking | Resolve a target alias for effective inspection. Write one lock, run the application with the analyzer idle, execute the analyzer, and reject the lock after the analyzer package changes. Reject an unsatisfied generator version. |
| Authoring | Add a project reference, update an export while retaining an exact version, and change a package option while retaining its version interval. Reject an invalid editor preview and verify a failed CLI edit leaves the file byte-identical. |
| Semantic identity | A run environment change appears in the graph diff. Moving a declaration in the document preserves the composition fingerprint. |
| Source membership and execution | A deliberately uncompilable unlisted source stays out of the build. Count benchmark process launches with and without warm-up. Open the ZIP and check the executable, staged configuration, and CPS metadata. |

The public consumer workflow and scaffold matrix run in CI and in CLI release verification. Focused CLI and editor tests cover individual diagnostics and command contracts.

## Architectural direction

The durable boundary is an immutable selected workspace product graph. Each product owns its usage requirements and each operation selects the nodes it consumes. Backend target generation, dependency locking, inspection, and execution should share those facts. One physical product per project, typed package exports, optional runtime libraries, and generated CMake remain useful constraints.

### Joint package resolution implementation

The CLI collects selected target project references before acquiring packages.
Each linkage closure supplies its active requirements to the resolver. The
resolver revisits those requirements as exports activate, and retries earlier
parent releases when necessary. Project graphs, locks, and native builds use
the selected versions. A diagnostic for disjoint ranges includes the referring
manifests. Artifact compatibility is checked after version selection.

The consumer workflow builds and locks a diamond against the highest common
release, verifies the independent selection for one branch, and exercises a
disjoint range at the build entry point. Resolver tests cover transitive ranges,
older parent releases, host tools, and project order.
