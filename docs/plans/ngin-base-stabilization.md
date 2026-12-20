# NGIN.Base stabilization and completion plan

**Recommendation.** Stabilize the eight existing components before
adding another subsystem. The release candidate is ready when callers can rely
on the documented failure, ownership and performance contracts across supported
platforms. The final decision requires evidence for the same candidate revision.

This plan covers [NGIN.Base](../../Dependencies/NGIN/NGIN.Base),
[its package wrapper](../../Packages/NGIN.Base/NGIN.Base.nginpkg) and affected
consumers. It continues the [expansion milestone](ngin-base-completion-plan.md).
The [async requirements](../../Dependencies/NGIN/NGIN.Base/docs/AsyncRuntime/Requirements.md)
and [task register](../../Dependencies/NGIN/NGIN.Base/docs/AsyncRuntime/Tasks.md)
own R01–R23 and T01–T27. Update those records as the work lands. The separate
[coroutine API draft](async-coroutine-redesign.md) remains outside this milestone.

## Implementation status on 2026-12-20

**Ready for the native Linux, Windows and macOS matrix.** All seven
implementation phases and the phase 0 baseline are complete. All 20 Base
jobs and six workspace jobs passed on the [tested revisions](#native-confirmation-on-the-pinned-candidate).
Native Linux passed both complete performance series. WSL2 still misses
file latency limits. See the [candidate audit](../../Dependencies/NGIN/NGIN.Base/docs/ReleaseReadiness.md)
for source digests, test results, migration notes and native commands.
The [committed comparison](../../Dependencies/NGIN/NGIN.Base/docs/measurements/committed-runtime.csv)
preserves results alongside the [runner follow-up](../../Dependencies/NGIN/NGIN.Base/docs/measurements/runner-runtime.csv)
and [first comparison](../../Dependencies/NGIN/NGIN.Base/docs/measurements/stabilization-runtime.csv).
The [workspace runtime jobs](../../.github/workflows/base-runtime.yml) verify
Hello.IO and capture native measurements for the pinned Base revision.
The baseline observations below describe the reviewed revision. Checked items
have recorded evidence. Native Windows and macOS CI provide platform verification.

| Phase | Result |
| --- | --- |
| 0–2 | All six original failures have regression coverage. GCC Debug passed 1,065 non-package cases with seven documented skips. Focused Clang, ASan/UBSan and TSan checks passed on supported hardware. |
| 3 | The follow-up builds fixed Apple headers, Windows DLL exports, Linux shared loading and AArch64 context preservation. The hosted sanitizer run executed AVX-512, and AppleClang ran NEON. |
| 4 | Serialization now needs only Foundation. The nine wrapper names match the CMake exports. Hello.IO exercises the named IO and Net libraries. The portable local endpoint query passed Linux, Windows and macOS checks. All three native Hello.IO jobs passed. |
| 5 | T22 and T23 passed on native Linux. Two independent runs each passed 47 matched and 37 historical gates. The WSL2 repeat passed 45 and 33 respectively. |
| 6 | Ownership and API guides, CLI, Core, Log, Reflection, ECS, UI async, workspace workflow, workspace CTest and the four Hello examples passed local checks. T24 consumer checks and T25/T26 native checks passed on the tested implementation. |
| 7 | Updated the workflow, installed consumers, provider checks, measurements and size inventory. The earlier expansion plan’s CI item passed on `0b00203`. T27 completed on `6f9be8b` with workspace `31e27ef`. |

Use the [native verification instructions](../../Dependencies/NGIN/NGIN.Base/docs/ReleaseReadiness.md#native-verification-and-release-decision)
and the workspace commands below together. For native Windows use an x64 MSVC
developer shell and save the complete IOCP results. For macOS record AppleClang,
SDK, kqueue, fallback, fiber and NEON results. Keep unavailable backend skips
visible. The first stabilization commit was `ce18418`, pinned by workspace `46ea560`.
The runner and native build follow-up is `09f65f8`, pinned by `e0812ed`.

[Workspace run 50687058580](https://github.com/NGIN-ORG/NGIN/actions/runs/50687058580)
passed Linux and Windows Hello.IO. The macOS CLI build required an explicit
`<algorithm>` include. Both native hosts completed five timing rounds.
[macOS results](https://github.com/NGIN-ORG/NGIN/actions/runs/50687058580/artifacts/17391221226)
show median cancellation and shutdown of 26 and 73.292 µs, fallback files
and zero retained bytes across the measured overload cases.
[Windows results](https://github.com/NGIN-ORG/NGIN/actions/runs/50687058580/artifacts/17391650256)
show 20.3 and 95.7 µs respectively. Two Windows allocation fixtures correctly
rejected incomplete PMR instrumentation. Repeat with the static MSVC runtime
so replacement new covers the standard resource. For native reproduction of
the benchmark build use `cmake --preset benchmarks -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded`
in a fresh tree. The Debug tests and shared library checks keep their normal CRT.

[Workspace run 50688293402](https://github.com/NGIN-ORG/NGIN/actions/runs/50688293402)
used `d7b590a` and `8ae3372`. Hello.IO passed on Linux, macOS and Windows.
The [macOS artifact](https://github.com/NGIN-ORG/NGIN/actions/runs/50688293402/artifacts/17391003097)
records five timings per fixture and separate allocation checks. Median
cancellation and shutdown took 27.041 and 60.125 µs. Native files are
unavailable on Darwin. The fallback workload returned to zero retained bytes.
The [Windows artifact](https://github.com/NGIN-ORG/NGIN/actions/runs/50688293402/artifacts/17390564538)
records all five rounds and three successful allocation fixtures. The static
CRT restored PMR coverage. Median cancellation and shutdown took 18.6 and
114.9 µs. Native and fallback file overload each completed 5,120 operations
with no retained bytes after teardown. Native CI evidence satisfies R22 when the required
checks pass on the candidate.

The [Linux workflow](../../.github/workflows/base-performance.yml) reconstructs
the original, checkpoint, previous revision and pinned candidate in separate trees.
Run [the comparison script](../../Tools/scripts/measure_base_runtime.py) with
`--report-only` and a directory containing the extracted `evidence/` folder
to repeat the calculations. The job reports any missed limits as a failure
and retains the original logs and binary hashes.

Base `0b00203` addresses the four AppleClang and thirteen MSVC failures in
[run 50687904837](https://github.com/NGIN-ORG/NGIN.Base/actions/runs/50687904837).
LocalEndpoint and native IOCP cases already passed that run. It also passed
all six installed configurations, both sanitizers, all Linux toolchains, the
three provider jobs, scan configurations and corpus replay. The
[native Linux timing run](https://github.com/NGIN-ORG/NGIN/actions/runs/50688619928)
passed all 37 historical limits but missed five matched limits. The next
comparison uses `d7b590a` as its previous revision. The
[root allocation trial](../../Dependencies/NGIN/NGIN.Base/docs/measurements/root-runtime.csv)
separates the root change from the subsequent supervisor search change.
The CLI smoke script now passes configuration only to build and run.
All three script targets passed after refreshing the old single-profile
Reflection lock in the build tree with `ngin package update-lock`.

[Base run 50691201347](https://github.com/NGIN-ORG/NGIN.Base/actions/runs/50691201347)
verified all 13 MSVC and four AppleClang fixes on `0b00203`.
[Workspace run 50691242254](https://github.com/NGIN-ORG/NGIN/actions/runs/50691242254)
passed all five jobs on `a8a4d46`. The [native measurements](../../Dependencies/NGIN/NGIN.Base/docs/ReleaseReadiness.md#native-verification-after-the-msvc-and-supervisor-fixes)
include file retention, idle CPU, cancellation and shutdown. The
[Linux performance job](https://github.com/NGIN-ORG/NGIN/actions/runs/50691242255)
passed 41/47 matched and 37/37 historical limits. WSL2 passed 46/47 and 19/37.
These are independent comparisons. Neither host satisfied every limit.

All 20 jobs on `0b00203` ultimately passed, including ASan/UBSan and TSan.
The [next comparison](../../Dependencies/NGIN/NGIN.Base/docs/ReleaseReadiness.md#single-worker-acceptance-and-udp-test-correction)
isolates the single-worker wait in Base `85a11d0` with workspace `b9ca52a`.
The [native run](https://github.com/NGIN-ORG/NGIN.Base/actions/runs/50693237235)
passed Windows. AppleClang exposed an immediate UDP receive after send
completion in the admission test. Base `6f9be8b` changes the test and audit
only. A bounded WouldBlock retry checks the recovered packet and a distinct
payload identifies any delayed rejected send. The two affected regression
cases each passed 100 times. Both sanitizers passed 180 focused cases before
the test correction and 21 affected cases after it. Core passed all 44
checks and UI passed all six async checks after the scheduler change.

[All five integration jobs](https://github.com/NGIN-ORG/NGIN/actions/runs/50693269169)
passed on `b9ca52a`. Median cancellation and idle shutdown took 23.3 and
125.4 µs on [Windows](https://github.com/NGIN-ORG/NGIN/actions/runs/50693269169/artifacts/17393526493)
and 31.125 and 57.292 µs on [macOS](https://github.com/NGIN-ORG/NGIN/actions/runs/50693269169/artifacts/17393696714).
Every measured overload case returned to its original live allocation count.

## Native confirmation on the pinned candidate

The [Base matrix](https://github.com/NGIN-ORG/NGIN.Base/actions/runs/50694058486)
tested `6f9be8bc564cb2591365bee97a04159e554219db`. The [workspace jobs](https://github.com/NGIN-ORG/NGIN/actions/runs/50694445680)
tested `31e27ef0609d48a5c44f5621cf3e5c90061ce822`. The workspace now pins
Base `eaea5f773f7d38b08de00839f66fdc9161c3a4f7` to include the audit.
`git diff --exit-code 6f9be8b eaea5f7 -- . ':!docs'` in the Base repository
confirmed no changes outside documentation and its measurement records.
Hello.IO passed on
all three operating systems. Both native hosts completed five serial rounds
and the three allocation fixtures. Every overload case drained to zero.
R22 uses these results directly.

| Host and artifact | Debug result and capabilities | Median cancellation / shutdown |
| --- | --- | --- |
| [Windows x64, MSVC 19.52](https://github.com/NGIN-ORG/NGIN/actions/runs/50694445680/artifacts/17393678068) | [1,029 passed](https://github.com/NGIN-ORG/NGIN.Base/actions/runs/50694058486/job/156427667050), five disabled TLS cases skipped. IOCP cancellation, shutdown, handle lifetime, AVX-512, native and fallback files ran. Static and shared installed consumers passed. | 22.2 / 105.8 µs |
| [macOS ARM64, AppleClang 21](https://github.com/NGIN-ORG/NGIN/actions/runs/50694445680/artifacts/17393971652) | [1,026 passed](https://github.com/NGIN-ORG/NGIN.Base/actions/runs/50694058486/job/156427666990). Eight skips cover IOCP, native files, AVX-512 and five disabled TLS cases. kqueue, fibers, NEON, UDP recovery, fallback files and shared consumers passed. | 31.333 / 54.209 µs |

The [ASan/UBSan job](https://github.com/NGIN-ORG/NGIN.Base/actions/runs/50694058486/job/156427666821)
passed 1,071 cases with six skips and ran the AVX-512 kernel. The
[TSan job](https://github.com/NGIN-ORG/NGIN.Base/actions/runs/50694058486/job/156427666875)
passed 1,070 cases with seven skips. Both used GCC 15.2.
The separate OpenSSL provider run exercised TLS. The macOS fallback
cold-open samples varied from 150 to 18,277.6 µs. The file figures on
that platform have no matched Linux-equivalent native backend.

The [first native Linux run](https://github.com/NGIN-ORG/NGIN/actions/runs/50693269250/artifacts/17394130757)
on `85a11d0` passed 47/47 matched and 37/37 historical gates in one series.
On the four-vCPU EPYC 9V74, idle CPU fell 98.17–99.73%. Median cancellation
was 178.243 µs and shutdown was 48.011 µs. Git confirms the runtime,
benchmarks, build definitions and controls are unchanged in `6f9be8b`.

The [final native Linux job](https://github.com/NGIN-ORG/NGIN/actions/runs/50694445236)
on the four-vCPU EPYC 7763 repeated the full comparison using `6f9be8b`.
It passed every [matched and historical limit](../../Dependencies/NGIN/NGIN.Base/docs/measurements/native-acceptance.csv)
independently. The [artifact](https://github.com/NGIN-ORG/NGIN/actions/runs/50694445236/artifacts/17394246270)
keeps the host details, exact revisions, build caches and 88 process logs.
Idle CPU fell 98.44–99.79%. Cancellation and shutdown took 197.448 and
64.450 µs. The [audit](../../Dependencies/NGIN/NGIN.Base/docs/ReleaseReadiness.md#r21-on-native-linux)
details allocations, fairness, mixed traffic and latency ranges.

**WSL2 remains a performance limitation.** Native Linux is the release
measurement platform. The [two WSL2 comparisons](../../Dependencies/NGIN/NGIN.Base/docs/ReleaseReadiness.md#wsl2-limitation)
missed native cold-open limits against the rebuilt control both times.
The bounded repeat also missed matched fallback cold open. WSL2 passed
33/37 historical limits on that repeat. No limits or workload parameters
changed, and no metric was combined across hosts.

## Requirement and verification index

The [task register](../../Dependencies/NGIN/NGIN.Base/docs/AsyncRuntime/Tasks.md)
maps each requirement to its tasks. The index below identifies the implementation
and executable checks in the pinned Base tree. Test names are file stems under
[`tests/Async`](../../Dependencies/NGIN/NGIN.Base/tests/Async) unless qualified.
The [audit](../../Dependencies/NGIN/NGIN.Base/docs/ReleaseReadiness.md) records
the test configurations, counts and limitations. A test here identifies coverage.
Release acceptance also requires the results in phases 5 through 7.

| Requirement | Implementation | Checks and evidence |
| --- | --- | --- |
| R01 | Runtime loop, runner, manual and external driving | IO/RuntimeLoopTests, IO/RuntimeRunnerTests, Hello.IO |
| R02 | Task start and single result consumption | Task, Sequential, ChildLifetime |
| R03 | Direct child await and ownership in Task | Sequential, structural depth counters in AsyncRuntimeBenchmarks |
| R04 | Ready Task representation and frame accounting | Ready, AsyncRuntimeAllocationBenchmarks |
| R05 | AsyncEnvironment and TaskContext inheritance | Environment, TaskContext |
| R06 | ExecutorTransitions and caller restoration | ExecutorTransitions, ExecutorAffinity, IO/ExecutorPlacement, Net/ExecutorPlacement |
| R07 | WorkBudget, inline dispatch and forced deferral | Sequential, IO/RuntimeLoopTests, fairness counters in AsyncRuntimeBenchmarks |
| R08 | TaskScope ownership and scoped operations | ScopedOperation, ChildLifetime, ScopeAdmission |
| R09 | Inherited cancellation and registrations at suspension | Cancellation, TaskContext, [T10 registration measurements](../../Dependencies/NGIN/NGIN.Base/docs/AsyncRuntime/Stage2.md) |
| R10 | Completion publication and operation retirement | Completion, CompletionAwait, IO/FileOperationGateTests |
| R11 | Wait-only cancellation and operation stop | ScopedOperation, FirstCompleted, Cancellation |
| R12 | TaskScope closure and asynchronous join | TaskScope, WithScope, ScopeAllocation |
| R13 | ScopeReport and sibling policy | TaskScope, ScopedWhenAll, WithScope |
| R14 | Non-consuming observation and owning Race | FirstCompleted, Race |
| R15 | WithDeadline, WithTimeout and stop reasons | Deadline, StopReason |
| R16 | TaskSupervisor transfers and shutdown | TaskSupervisor, IO/RunTaskTests |
| R17 | Admission limits and guaranteed completion delivery | ScopeAdmission, IO/AsyncDispatchTests, IORuntimeFileAllocationBenchmarks, [resource bounds](../../Dependencies/NGIN/NGIN.Base/docs/AsyncRuntime/ResourceBounds.md) |
| R18 | File gates, socket state and backend retirement | IO/AsyncFileHandleTests, IO/IocpFileBackendTests, Net/SocketStateTests, Net/SocketOperationTests |
| R19 | RuntimeRunner and supervisor drain | IO/RuntimeRunnerTests, IO/RuntimeTests, Net/RuntimeTests, TaskSupervisor |
| R20 | Async and runtime timing and allocation fixtures | [Attribution](../../Dependencies/NGIN/NGIN.Base/docs/AsyncRuntime/OptimizationPlan.md), [raw comparison](../../Dependencies/NGIN/NGIN.Base/docs/measurements/native-acceptance-samples.txt) |
| R21 | End-to-end file, network and mixed workloads | Phase 5, [matched and historical limits](../../Dependencies/NGIN/NGIN.Base/docs/measurements/native-acceptance.csv) and [WSL2 limitation](../../Dependencies/NGIN/NGIN.Base/docs/ReleaseReadiness.md#wsl2-limitation) |
| R22 | Standalone, installed and workspace builds | Phases 3, 4 and 6. Native CI results qualify on Windows and macOS |
| R23 | Public headers, guides, ownership example and package bindings | Base.Async.Readme.Ownership, public header checks, installed consumers and Hello.IO. R21 and R22 passed on the native matrix |

T01–T21 retain their stage records. T22 has refreshed Linux evidence.
T23 controls performance acceptance, T24 covers the implemented consumer
transition, T25 and T26 cover native results and T27 owns final sign-off.
The expansion checklist's CI item is tracked by the phase 7 matrix below.

## Delivery order

| Phase | Deliverable | Starts after | Exit decision |
| --- | --- | --- | --- |
| 0 | Reproducible baseline and regression cases | Immediately | Each finding has an observable failure and expected result |
| 1 | Whole-file and framed-stream correctness | 0 | Partial work cannot appear successful or corrupt the next operation |
| 2 | Container, reclamation and failure contracts | 0 | Injected failures preserve invariants and owned memory is released |
| 3 | Native builds and sanitizer recovery | 0 | All three failed hosted jobs have a verified resolution |
| 4 | Component dependencies and portable endpoint queries | 1–3 | Isolated packages and direct consumers work with their declared dependencies |
| 5 | Async correctness and performance acceptance | 1–4 | Refresh T22 and close T23 against the original thresholds |
| 6 | API documentation, workspace and native validation | 5 | Close T24, then T25 and T26 on the candidate |
| 7 | Release decision | 6 | Close T27 and verify the full release matrix |

Phases 1–3 can proceed independently. Start collecting platform logs and preparing
performance fixtures during phase 0. Land each numbered item with its focused
tests and matching API documentation. Reserve the final documentation pass for
cross-component consistency. Keep unrelated feature work separate.

Start with the short-write regression in 1.1. It has a small implementation
surface and a direct data-loss check. In parallel, capture the failing platform
jobs while their logs are available. Keep each reviewed change buildable.
When commits are authorized, land Base changes in the submodule first, then
update the workspace pointer together with any dependent consumer changes.

## Phase 0 — Establish the baseline

The reviewed Base revision is `3f184f00d21764578b420a3f51caf4a1d103b87e`.
These observations establish the starting point. Future test counts may grow.

| Evidence | Observed result |
| --- | --- |
| Linux GCC 15.2 Debug | 345 standalone header checks compiled. Of 1,049 non-package tests, 1,042 passed and seven skipped |
| Skips | Windows IOCP, AVX-512 hardware and five provider-dependent TLS cases. The separate OpenSSL build passed all six TLS tests |
| Integration | Seven installed-consumer scenarios and all three Hello.IO modes passed with native I/O and local loopback access |
| [Hosted run 48437217276](https://github.com/NGIN-ORG/NGIN.Base/actions/runs/48437217276) | Linux GCC, Linux Clang, TSan and installed consumers passed. ASan/UBSan, macOS and Windows failed |
| Review probes | Six behavioral failures detailed in phases 1 and 2. The probes ran outside the repository and need permanent regression coverage |

### Work

1. **0.1 Capture source and environment.** Record the workspace and Base revisions,
   local diff identity, compiler, standard library, OS, CPU features, selected
   file and socket backends, provider settings, linkage and build configuration.
   Preserve the original failing output. Distinguish unavailable capabilities
   from product failures by repeating affected cases on a capable host.
2. **0.2 Establish deterministic fixtures.** Extend
   [FailureInjection.hpp](../../Dependencies/NGIN/NGIN.Base/tests/Support/FailureInjection.hpp)
   for allocator counts and construction failures. Use scripted `IFileHandle`
   and `IByteStream` implementations for short transfers and terminal outcomes.
   Keep forced termination and process resource limits inside child fixtures.
   Use barriers for reader and worker lifetimes. Avoid sleep-based race tests.
3. **0.3 Inventory existing guarantees.** Map the
   [hardening criteria](../../Dependencies/NGIN/NGIN.Base/docs/HardeningPlan.md)
   to current tests and APIs. Carry forward valid coverage for allocators,
   smart pointers, work items, schedulers, cancellation, scopes and combinators.
   Check the current `Race` contract where the older plan names `WhenAny`.
   Record uncovered paths against the phase that owns them.

### Regression test locations

Paths are relative to the [Base test suite](../../Dependencies/NGIN/NGIN.Base/tests/).
Keep portable fixtures independent of platform-specific integration tests.

| Work | Existing coverage to extend | Additional fixture |
| --- | --- | --- |
| 1.1–1.2 | `IO/LocalFileSystemTests.cpp`, `IO/VirtualFileSystemTests.cpp` | Scripted whole-file helper tests and an isolated resource-limit process |
| 1.3, 4.2 | `Net/NetSocketTests.cpp`, `Net/SocketStateTests.cpp` | In-memory framed stream with controlled partial transfers and cancellation |
| 2.1–2.2 | `Containers/ConcurrentHashMapCoverage.cpp`, `Containers/ConcurrentHashMapStress.cpp` | Allocation countdown, throwing callbacks and barrier-controlled readers |
| 2.3 | `Memory/EpochReclaimerTests.cpp` | Worker exit, cross-thread drain and slot reuse |
| 3.1–3.2 | `SIMD/VecScalarTests.cpp`, `SIMD/AVX512RuntimeTests.cpp`, `Async/Fiber.cpp` | Native backend identity and execution checks |
| 4.1 | `PackageConsumer/main.cc`, `cmake/RunInstalledConsumer.cmake` | Clean-prefix consumers with positive and negative dependency checks |

**Acceptance**

- [x] Each of 1.1–1.3 and 2.1–2.3 has a failing baseline case, a positive control
  and a specified postcondition. Preserve the failing run before landing each fix.
- [x] Every hosted failure has a run link and available diagnostics or a named
  reproduction step. Missing Windows logs remain an unknown cause.
- [x] The evidence record distinguishes passed, failed, skipped and unverified
  checks. Changes in test discovery or skip counts have an explanation.

## Phase 1 — Make I/O outcomes reliable

### 1.1 Complete append operations

[AppendAllText](../../Dependencies/NGIN/NGIN.Base/src/NGIN/IO/FileSystemUtilities.cpp)
returned success after appending four of eight bytes under a file-size limit.
Reuse the existing write-all loop for append mode. Advance by the actual count,
stop on zero progress, preserve the first write error and report flush failure.
Document that failure may leave a written prefix and that concurrent appends can
interleave across multiple writes.

**Acceptance**

- [x] Script writes of 3, 1 and 4 bytes. The original file prefix survives and
  exactly eight bytes are appended in order. Empty input and file creation work.
- [x] Zero progress, a late write error and a failed flush each return failure
  without an infinite loop, duplicated bytes or false success. Exercise a real
  short write on POSIX in addition to the portable fixture.

### 1.2 Make whole-file reads survive allocation failure

A 128 MiB sparse file under a 64 MiB process address-space limit caused
`ReadAllText` to terminate. `ReadAllBytes` reserves storage and grows a vector
inside `noexcept`. Text conversion can allocate again.
Trace the [whole-file helpers](../../Dependencies/NGIN/NGIN.Base/include/NGIN/IO/FileSystemUtilities.hpp)
through the filesystem, path and error constructors. Check size conversions and
growth, including files that change size after opening.

Prefer preserving the typed `Result` boundary. Specify how resource exhaustion
maps to `IOError` and construct the fallback error without allocating. Review
any new public error code before introducing it. Handle allocation failures at
the first throwing boundary, since an outer catch cannot recover after an inner
`noexcept` function terminates. Apply the same rule to temporary paths and
cleanup during atomic writes.

**Acceptance**

- [x] Initial reserve, growth, text conversion and diagnostic creation can each
  fail without terminating the process. The caller receives the documented
  error, the file closes and a subsequent small read succeeds.
- [x] Empty, shrinking, growing and multi-chunk files produce exact contents.
  Oversized requests fail before narrowing. Failed atomic writes before
  replacement preserve the original destination and attempt temporary cleanup.
- [x] Reconcile [AtomicWriteOptions](../../Dependencies/NGIN/NGIN.Base/include/NGIN/IO/AtomicWriteOptions.hpp)
  with the [I/O guide](../../Dependencies/NGIN/NGIN.Base/docs/IO.md). The header
  promises directory flushing while the helper currently flushes only the file.
  Prefer the guide's file-only guarantee for the convenience helper and retain
  explicit directory flushing through `ReplaceOptions::flushParentDirectory`.
  Test the agreed policy, unsupported capabilities and post-rename flush failure
  separately. A failure after rename must describe the destination as changed.

### 1.3 Define framed-stream recovery

[ReadMessageAsync](../../Dependencies/NGIN/NGIN.Base/include/NGIN/Net/Transport/Filters/LengthPrefixedMessageStream.hpp)
consumes the header before detecting a small receive buffer. In the review,
a five-byte message with a four-byte buffer produced `InvalidTaskUsage`.
The next read interpreted bytes inside the rejected payload as another frame.

Return `NetErrorCode::MessageTooLarge` for insufficient capacity on a valid
buffer. Reserve usage faults for invalid caller state. The proposed recovery
policy is to close the framed stream when framing is lost and reject later
operations predictably. This avoids an unbounded drain. Define what happens
to the opposite direction and outstanding operations before implementing it.
Apply the policy to partial header and payload transfers in both directions,
including EOF, cancellation and write failure. Preserve the original outcome.

**Acceptance**

- [x] A fragmented stream round-trips empty, exact-capacity and consecutive
  frames. A rejected frame followed by a valid frame never emits payload bytes
  as a new message. Assert the documented terminal state on reuse.
- [x] Test stops before transfer, mid-header and mid-payload. Check zero
  progress, EOF, oversized input and repeated close. No automatic retry sends
  a duplicate prefix. The caller's buffer remains borrowed only as documented.

## Phase 2 — Harden memory ownership and error propagation

### 2.1 Roll back partial map construction

Failure on allocator call four left two allocations live in
[ConcurrentHashMap](../../Dependencies/NGIN/NGIN.Base/include/NGIN/Containers/ConcurrentHashMap.hpp).
Give each completed shard a rollback owner until construction succeeds. Reuse
the existing table destruction path and handle failure inside the current shard.

- [x] **Acceptance.** Fail every table and bucket allocation in turn for one
  and multiple shards. Every failed construction returns allocation counters
  to baseline. A subsequent successful construction, use and destruction also
  balances allocations under ASan/UBSan.

### 2.2 Make publication and retirement consistent

`Remove` published a new chain before allocating its
[retirement record](../../Dependencies/NGIN/NGIN.Base/include/NGIN/Containers/detail/ConcurrentHashMapDetail.hpp).
When allocation failed, lookup reported the key absent and `Size()` still
returned one. Prepare replacement storage and retirement metadata before
publication. Keep publication, count adjustment and retirement handoff
non-throwing. Roll back prepared objects on earlier failure.

Review insert, replacement, upsert, removal, resize, reserve and clear. State the
guarantee per shard for multi-shard operations. Check size arithmetic before
bucket rounding and allocation. Give tests a deterministic way to fail retirement
metadata allocation, which currently bypasses the map allocator.

**Acceptance**

- [x] Fail each allocation and throwing key, value, hash, equality and updater
  operation. After quiescence, lookup, enumeration, `Size()` and `Empty()` agree.
  Failed single-key operations preserve the prior mapping. Later mutations work.
- [x] Exercise collisions, pinned readers, concurrent growth and teardown under
  `ManualQuiesce`, `LocalEpoch` and `HazardPointers`. Nothing is reclaimed while
  protected. After release and the prescribed drain, no retired allocation remains.
- [x] Compare lookup and mutation performance with the reviewed revision using
  the same workloads. Record throughput, latency, allocations and peak retained
  memory. Explain any regression against the [hardening guardrails](../../Dependencies/NGIN/NGIN.Base/docs/HardeningPerformance.md).

### 2.3 Resolve the standalone reclaimer's thread-exit contract

[EpochReclaimer](../../Dependencies/NGIN/NGIN.Base/include/NGIN/Memory/EpochReclaimer.hpp)
is experimental and separate from the map's internal policies. A worker retired
one object and exited. Five drains on another thread invoked zero callbacks.
The implementation also consumes one of 4,096 slots per participating thread
over the process lifetime.

Transfer pending work to an owner that survives thread exit. Specify who may
drain it, when a thread record can be reused, what happens at concurrent capacity,
and how shutdown interacts with thread-local cleanup. Keep nested guards active
until the outermost exit. Preserve the experimental designation and make the
umbrella exposure an explicit decision in phase 6.

**Acceptance**

- [x] A retiring worker exits below the batch threshold with a reader pinned
  elsewhere. Draining while protected runs zero callbacks. After release, another
  thread drains exactly once. Repeated drains and reentrant retirement are safe.
- [x] More than 4,096 sequential short-lived participants complete with bounded
  record use. Exercise simultaneous capacity separately. ASan/UBSan and TSan
  report no lifetime errors or races in these fixtures.

### 2.4 Audit public failure boundaries

Inventory `noexcept` functions that allocate, copy diagnostic data, invoke
user code or transfer ownership. Start with `ConcurrentHashMap::Contains`,
string interning, allocator-aware containers, filesystem helpers and async
submission. For each, record whether failure propagates, returns a typed result,
or violates an explicit programmer precondition. Correct declarations and
implementations together. Keep scheduler rejection, domain error, fault and
stopped completion distinct.

- [x] **Acceptance.** Every identified boundary has a rationale and a matching
  failure test where failure is supported. Throwing hash/equality callbacks
  behave consistently across lookup methods. Allocation and submission failures
  leave no live frames, permits, registrations or leaked storage. Run the
  affected lifetime and concurrency tests with the appropriate sanitizers.

## Phase 3 — Restore native and sanitizer coverage

Use the [correctness workflow](../../Dependencies/NGIN/NGIN.Base/.github/workflows/correctness.yml)
and preserve successful Linux GCC, Clang, TSan and package runs. Diagnose the
three failures independently. Distinguish toolchain, infrastructure and
implementation causes in the evidence.

| Item | Implementation work | Acceptance |
| --- | --- | --- |
| 3.1 SIMD | Reproduce both [runtime scan failures](../../Dependencies/NGIN/NGIN.Base/tests/SIMD/VecScalarTests.cpp) on AVX-512 hardware under ASan/UBSan. Record actual dispatch, CPU/OS state, compiler flags and the first failing call. Trace `FindAnyByte` through the separately compiled variants and compare with scalar output. Check translation-unit consistency and alignment before deciding on a fix. | Both formerly failing cases execute and pass under sanitizers. Cover empty, aligned, unaligned, boundary, tail, hit and miss cases. Verify scalar, SSE2, AVX2, AVX-512 and native NEON on capable hosts. Unsupported hosts choose a valid fallback. |
| 3.2 macOS | Match [fiber source selection](../../Dependencies/NGIN/NGIN.Base/cmake/NGINBaseSources.cmake) to [the configured backend](../../Dependencies/NGIN/NGIN.Base/include/NGIN/Execution/Config.hpp). Exclude incompatible ELF assembly on Darwin. Check SDK feature definitions before including `ucontext.h`. Select an available ARM wait hint in [Defines.hpp](../../Dependencies/NGIN/NGIN.Base/include/NGIN/Defines.hpp). | Native AppleClang on ARM64 builds all components and standalone headers. Fiber creation, switching, return and teardown pass, along with thread, scheduler and synchronization tests. Verify Linux ARM64 still builds its selected backend. |
| 3.3 Windows | Recover the failed job's diagnostics or capture a fresh MSVC run for the reviewed source. Identify the first failing step, preserve its log and add a focused regression if code is responsible. Keep infrastructure fixes separate. | A Windows runner completes configure, build and test. Record the original cause or the evidence that it could not be reproduced. Full native IOCP acceptance follows in phase 6. |

- [x] **Phase exit.** All three jobs pass on the corrected revision with the
  affected tests actually executed. No disabling a backend, suppressing a
  sanitizer report or silently excluding a platform to obtain a pass.

## Phase 4 — Tighten component boundaries and complete the socket API

### 4.1 Prove the smallest usable Serialization package

The review linked the entire Linux static Serialization archive against
Foundation alone and parsed JSON and XML. The
[component graph](../../Dependencies/NGIN/NGIN.Base/cmake/NGINBaseComponents.cmake)
still pulls in IO, IORuntime and Execution. Confirm the result across supported
configurations before removing the IO edge.

1. Audit headers, compiled references, exported target properties and downstream
   users. Declare any real IO use directly in the consuming target. In particular,
   check the CLI, Core and MetaGen for accidental transitive dependencies.
2. If independent, update dependency computation, the
   [header ownership checks](../../Dependencies/NGIN/NGIN.Base/cmake/NGINBaseComponentHeaders.cmake),
   [component documentation](../../Dependencies/NGIN/NGIN.Base/docs/Components.md)
   and package tests together. Preserve the aggregate's full meaning and the
   separation of plaintext Net from IO, Crypto and NetTLS.
3. Extend the [isolated install matrix](../../Dependencies/NGIN/NGIN.Base/tests/CMakeLists.txt)
   with explicit Serialization and Crypto requests. Calculate expected closure
   from the intended contract independently of the generator. Exercise real
   public operations in each consumer. Check absent headers, targets, dependency
   discovery and rejected required-component requests in clean prefixes.

**Acceptance**

- [x] A Serialization-only consumer configures, links and runs JSON and XML
  using only Foundation and Serialization in static and shared builds. If an
  actual dependency prevents removal, retain the edge only with a minimal
  reproducer, a documented reason and an explicit decision on that exception.
- [x] Each of eight component requests and the complete package has a passing
  consumer. Only complete closures expose the aggregate. Explicit static/shared
  and preferred aliases resolve correctly. No optional provider is required
  by unrelated subsets. Verify both direct CMake and named workspace exports.

### 4.2 Expose a portable local endpoint

[Hello.IO](../../Examples/Hello.IO/src/main.cpp), socket tests and benchmarks
repeat native `getsockname` logic. Add a single typed query, proposed as
`SocketHandle::LocalEndpoint() const` returning `NetExpected<Endpoint>`.
Check handle lifetime and synchronization against the socket state contract.
Keep native calls and error translation in the platform sources. Reuse existing
address conversion, including IPv6 scope IDs. Document unopened, unbound and
closed behavior. Migrate the duplicated callers and remove obsolete OS includes.

- [x] **Acceptance.** TCP listeners and UDP sockets bound to port zero report the
  assigned nonzero port and correct address family. Connect or send to the
  reported loopback endpoint. Verify IPv4, available IPv6, moved and closed
  handles, native errors and runtime-bound sockets on all three platforms.
  Hello.IO uses only public Base calls for endpoint discovery.

## Phase 5 — Finish async and I/O runtime acceptance

### 5.1 Refresh Linux correctness evidence for T22

Run the current Async, Execution, IO and Net suites, portable loop checks,
sanitizers, independent headers, installed consumers and Hello.IO. Exercise
manual driving, background running and external execution. Include deterministic
interleavings for cancellation versus completion, stop during admission,
saturated queues, nested dispatch and shutdown with pending work.

- [x] **Acceptance.** Every admitted operation publishes one terminal result,
  restores the documented executor and retires borrowed storage before release.
  Verify shared-position ordering, independent offsets, flush and close barriers,
  duplex sockets, scope joining, deadline stop reasons, supervisor shutdown
  and semaphore permit recovery. Incomplete shutdown retains ownership until a
  later drain. Native and fallback file paths both execute.

### 5.2 Close T23 against the original baseline

Use the [measurement protocol](../../Dependencies/NGIN/NGIN.Base/docs/AsyncRuntime/OptimizationPlan.md),
[original thresholds](../../Dependencies/NGIN/NGIN.Base/docs/IORuntimeMeasurements.md)
and [T23 reproduction steps](../../Dependencies/NGIN/NGIN.Base/docs/AsyncRuntime/Performance.md).
The [file follow-up](../../Dependencies/NGIN/NGIN.Base/docs/AsyncRuntime/Phase2Files.md)
left fallback transfers, stat and historical cold-open limits unresolved.
[Caller-affinity measurements](../../Dependencies/NGIN/NGIN.Base/docs/AsyncRuntime/CallerAffinity.md)
improved several means in three runs. Repeat the full comparison before
deciding which optimizations remain necessary.

1. Compare original `203f704e`, diagnostic checkpoint `b44612e`, the preceding
   accepted implementation and the candidate on the same host and compiler.
   Verify the source identities and historical harnesses before collecting data.
2. Run five serial Release processes per supported timing fixture, rotating
   version order. Keep the original payloads, worker counts, cold measurements,
   100 warmups and 2,000 measured sequential I/O operations. Keep separate async
   and mixed-load sample counts. Exclude builds, profiling and allocation
   instrumentation from timing runs.
3. Report medians and ranges for native and fallback transfers, both stat modes,
   cold startup, ready UDP, suspended receive, spawn/yield/join, fairness,
   cancellation, idle activity and shutdown. Show historical and matched limits
   side by side. For missed gates, isolate one cost at a time, change one
   mechanism, rerun correctness and repeat the matched comparison.
4. Measure allocations separately with the three runtime allocation fixtures.
   Record frame versus bookkeeping costs, queue hops, registrations, retained
   and peak bytes. Preserve unfavorable results and explain noisy comparisons.

| Existing R21 measure | Required result |
| --- | --- |
| p50, p95 and p99 latency | Each at most 25% above original |
| Mean latency | At most 20% above original |
| Cold setup | At most 50% above original |
| Idle CPU and periodic network wakeups | At least 80% CPU reduction and zero periodic wakeups |
| Median single-operation cancellation and idle shutdown | Each below 1 ms |

**Acceptance**

- [x] Every applicable workload passes the original limits in each native Linux series. A faster helper or
  a successful benchmark exit cannot compensate for a failed end-to-end case.
- [x] R03/R04/R07/R09/R17 pass. Ready results incur zero scheduling and
  allocation. Depths 1, 8 and 64 add no per-helper queue hops, reservations or
  cancellation registrations within budget. Deeper chains remain stack-bounded
  and fair. Cannot-stop tokens incur zero cancellation-specific work.
  Overload is rejected before OS work and full teardown restores live bytes
  to baseline. Keep T23 open while any required measurement is missing or fails.

## Phase 6 — Reconcile public contracts and verify consumers

### 6.1 Finish T24 and classify the API

Update headers, examples and guides as a single contract review. For each
component, identify the central entry points, experimental APIs, internal
headers, ownership and invalidation rules, thread safety, error channels and
supported platforms. Document the intended source compatibility policy and
separately state what binary compatibility, if any, is promised.

| Discrepancy | Required resolution |
| --- | --- |
| [README](../../Dependencies/NGIN/NGIN.Base/README.md) mentions detached work | Show scoped spawn, supervised transfer, child await and the blocking bridge. Compile and run the example with an executor that makes progress. |
| [Containers guide](../../Dependencies/NGIN/NGIN.Base/docs/Containers.md) names `HashMap` and advertises lock-free guards | Use `FlatHashMap`. Describe the actual per-policy registration locks, traversal, writer synchronization, iteration consistency and quiescence. |
| Experimental reclaimer in [Memory.hpp](../../Dependencies/NGIN/NGIN.Base/include/NGIN/Memory.hpp) | Prefer explicit opt-in after auditing include users. If retained in the umbrella, mark experimental status and lifetime limits prominently. Check direct and umbrella includes. |
| Async and runtime guides reflect different checkpoints | Reconcile [Async](../../Dependencies/NGIN/NGIN.Base/docs/Async.md), [Execution](../../Dependencies/NGIN/NGIN.Base/docs/Execution.md), [IORuntime](../../Dependencies/NGIN/NGIN.Base/docs/IORuntime.md) and [runtime contracts](../../Dependencies/NGIN/NGIN.Base/docs/IORuntimeContracts.md) with actual placement, resource ownership, cancellation and shutdown behavior. Remove superseded paths after preserving evidence. |
| [Release audit](../../Dependencies/NGIN/NGIN.Base/docs/ReleaseReadiness.md) describes seven components and broader CI than currently defined | Regenerate inventories for all eight components. Link actual jobs and limitations from [platform support](../../Dependencies/NGIN/NGIN.Base/docs/PlatformSupport.md). Keep historical measurements clearly dated. |

- [x] **Acceptance.** Public examples compile and run against the intended
  targets. Every installed header has one owner and every standalone contract
  compiles independently. No active guide or consumer uses a removed API or
  promises stronger progress, durability or platform guarantees than tested.

### 6.2 Verify the workspace

Use the [workspace test guide](../contributing/testing.md) and the
[Hello.IO workflow](../../Examples/Hello.IO/README.md). Check CLI parsing and
process execution, Core loading, Reflection and MetaGen, Log, ECS and UI
scheduler integration against the candidate. Verify named package exports
and transitive links through the Composition Graph. Keep changes in authored
inputs and the responsible component.

- [x] **Acceptance.** `NGINCliTests`, Core and affected library tests pass.
  Hello.Native, Hello.Hosted, Hello.Reflection and all three Hello.IO modes
  build and run. All Hello.IO tasks join. Verify `ngin.workflow` and workspace
  CTest after composition changes. Record explicit dependency fixes and
  confirm Hello.Native still works without a framework dependency.

### 6.3 Obtain native evidence for T25 and T26

Collect native Windows CI results with the exact source revisions, MSVC
environment, commands below, benchmark settings and artifacts. Run the
corresponding AppleClang checks on native macOS as specified by R22. Record architecture, selected backends and skips.

- [x] **T25.** Windows IOCP file and socket completion, association lifetime,
  cancellation, close, shutdown, executor placement, Hello.IO and relevant
  benchmarks pass. Verify shared DLL consumers and exported symbols.
- [x] **T26.** macOS kqueue, host-loop wakeups, timers, fibers, file fallback,
  cancellation, shutdown, Hello.IO and relevant benchmarks pass. Verify native
  ARM64 paths. Linux portable-loop results remain separate evidence.

## Phase 7 — Decide whether to declare completion

### 7.1 Make the release checks repeatable

Compare the earlier CI checklist against the jobs actually executed. Keep fast
checks on changes and schedule expensive coverage separately if needed. Attach
a passing result for each required configuration to the candidate.

| Coverage | Required evidence |
| --- | --- |
| Native and sanitizers | Linux GCC and Clang, Windows MSVC, macOS AppleClang, separate Linux ASan/UBSan and TSan runs, the phase 3 ISA checks |
| Packaging | Clean static-only and shared-only installs on Linux and Windows, combined linkage on Linux, component and aggregate consumers, exported symbols and runtime loading |
| Optional providers | Default and disabled behavior, platform providers on their OS, separate supported OpenSSL, BoringSSL and libsodium builds, OpenSSL TLS integration, missing required provider and incompatible-option diagnostics |
| Serialization | Contiguous and incremental JSON/XML tests, arbitrary chunk boundaries, global limits and bounded runs of existing parser harnesses with recorded budgets and results |
| Performance | Phase 5 raw data, all threshold comparisons, changed hot-path benchmarks and a refreshed library-size inventory by component and linkage |

### 7.2 Close T27 and record the verdict

- [x] Map every R01–R23 requirement to the implementation, tests and evidence
  for the candidate. Reconcile T01–T27 and the earlier expansion checklist.
  Rerun affected checks after any candidate change.
- [x] All six regression cases, three failed CI jobs and phase acceptance
  criteria are resolved. No unexplained skips, outstanding correctness
  failures, missing required platforms or failed performance limits remain in the native matrix. The WSL2 limitation is recorded above.
- [x] Update the release audit with exact revisions, commands, results, known
  limitations and migration notes. Separate experimental APIs from the
  supported surface. Record **ready** or **hold** with the specific remaining
  work. Versioning and publication are separate release decisions.

## Verification commands and evidence

Run from `Dependencies/NGIN/NGIN.Base` in the appropriate native compiler
environment. Reuse configured trees when inputs are unchanged. During
implementation, select the affected targets and CTest cases. Use the complete
commands at the phase boundaries above.

```bash
cmake --preset tests
cmake --build --preset tests-debug
ctest --test-dir build/tests -C Debug --output-on-failure -LE Base.Package
ctest --test-dir build/tests -C Debug --output-on-failure -L Base.Package

cmake --preset tests-asan
cmake --build --preset tests-asan-build
ctest --test-dir build/tests-asan -C RelWithDebInfo --output-on-failure -LE Base.Package

cmake --preset tests-tsan
cmake --build --preset tests-tsan-build
ctest --test-dir build/tests-tsan -C RelWithDebInfo --output-on-failure -LE Base.Package
```

Run sanitizer presets on supported Linux toolchains. Use a separate tree for
provider-enabled tests. For example, on a host with OpenSSL 3 installed, run

```bash
cmake --preset tests -B build/tests-tls -DNGIN_BASE_TLS_WITH_OPENSSL=ON -DNGIN_BASE_TLS_REQUIRE_PROVIDER=openssl
cmake --build build/tests-tls --config Debug --target Net_TLSTests
ctest --test-dir build/tests-tls -C Debug -R '^Base\.Net\.TLS\.' --no-tests=error --output-on-failure
```

For the workspace smoke test, run from the NGIN root with the current CLI.
Use `ngin.exe` on Windows.

```bash
./build/dev/Tools/NGIN.CLI/ngin validate --project Examples/Hello.IO/Hello.IO.nginproj
./build/dev/Tools/NGIN.CLI/ngin build --project Examples/Hello.IO/Hello.IO.nginproj --configuration Debug --output build/manual/Hello.IO
./build/dev/Tools/NGIN.CLI/ngin run --project Examples/Hello.IO/Hello.IO.nginproj --configuration Debug --output build/manual/Hello.IO
./build/dev/Tools/NGIN.CLI/ngin test --project Examples/Hello.IO/Hello.IO.nginproj --configuration Debug --output build/manual/Hello.IO
```

Append a row to the release audit for every phase and for each independently
verified platform. Link raw logs or reproducible artifacts. Keep both the
original failure and the confirming run.

| Item | Base and workspace revisions | Host, toolchain and options | Command and artifact | Passed / failed / skipped | Decision and remaining work |
| --- | --- | --- | --- | --- | --- |
| Phase or task ID | Commit or source identity | OS, CPU, backend, linkage, provider | Exact invocation and log | Counts and skip reasons | Ready, hold or unverified |
