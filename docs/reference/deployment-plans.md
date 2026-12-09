# Deployment and execution plans

Typed plans are immutable execution contracts derived from the Composition
Graph. They contain no authored XML nodes.

## StagePlan

StagePlan combines the product artifact, active Plugin artifacts, runtime
files, assets, notices, symbols, and project files. Each input records owner,
reason, source, destination, and provenance. Destination collisions are errors
unless policy explicitly permits an identical replacement. Plugin staging does
not imply runtime loading. A staged directory contributes its contents relative
to the declared destination. A project can select a sibling directory inside
its workspace. A package directory contribution stays within the package root.

Staging assembles the complete layout in a sibling directory on the same
filesystem. An exclusive writer installs it after all copies succeed. Removed
inputs disappear, and a failed copy leaves the previous layout usable.
`ngin run --no-stage` and `ngin test --no-stage` check the selected
destinations and file contents before using an existing layout.

## RunPlan

RunPlan selects one Executable Run and binds its product or package Tool to a
staged executable. It retains ordered arguments, working directory, ordinary
environment values, external secret references, and prerequisites. Secret
contents never enter a plan or generated file.

## TestPlan

TestPlan binds one Test registration to the staged Executable. It preserves
ordered arguments, environment, timeout, and dependency instances in Test
context. A Test is a registration, not a product kind.

## BenchmarkPlan

BenchmarkPlan binds one Benchmark registration and additionally preserves
repetitions and warm-up settings. `WarmupSeconds` runs complete warm-up
invocations until the duration has elapsed. `Repetitions` sets the number
of subsequent invocations. Defaults are zero seconds and one repetition.
Each invocation gets its own timeout. A failed invocation stops the registration. `ngin benchmark` is distinct from Test
execution and benchmarks are not parallelized by default.

## PublishPlan

PublishPlan selects one Folder, Archive, or Installer declaration, expands
portable output placeholders, and classifies staged inputs. NGIN adds generated
CPS component metadata for each included product under `share/cps`. Each
library also receives a discoverable `.nginpkg` descriptor. Public and
interface Header items install under `include/<product>/<authored-path>`.
Exported include directories, definitions, compile options, link options and
library dependencies come from the same usage requirements as the source
build. A static library's private dependencies are link-only requirements.
After extracting the archive, add its descriptors to workspace package
discovery and use the library by package name. Backend fields
such as CPack variables are derived after the plan boundary.

Each plan has its own SHA-256 identity covering the Composition Identity,
adapter identity and version, and canonical plan content. Equivalent inputs
therefore serialize deterministically without conflating dependency-lock,
composition, and execution identities.
