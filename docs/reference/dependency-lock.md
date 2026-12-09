# Dependency lock and reproducibility

NGIN uses three deliberately separate derived identities:

| Identity | Covers | Does not cover |
| --- | --- | --- |
| Dependency lock | Exact acquired PackageInstances and artifact-selection facts | Active Exports, capability bindings, Actions, staging choices |
| Composition fingerprint | The complete canonical semantic Composition Graph | Backend/executor-only settings |
| Plan fingerprint | One complete derived executor plan plus its adapter identity | Unrelated plans |

All fingerprints are lowercase SHA-256 values prefixed with `sha256:`. They are
computed from typed canonical JSON envelopes; they never use platform-dependent
hash functions.

## Lock document

The dependency lock is generated output, not XML authoring. Its canonical JSON
root is `NGIN.ProfileLock`. The `profiles` object maps workspace profile names
to a fingerprint of the effective selection and a list of exact package instances.
Projects without declared profiles use host Debug and Release. Each package entry records:

- NGIN package name and exact semantic version;
- consuming project manifests, qualified by the root of their joint resolution;
- source binding, host or target context, and PackageInstance fingerprint;
- provider kind, native coordinate, native version, and revision;
- integrity and provider-native artifact identity;
- whether the provider result is hermetic;
- the BinaryCompatibility facts used by the artifact;
- artifact-affecting Options.

Entries are ordered by PackageInstance fingerprint and object members are
lexicographically ordered. Parsing and reserializing a valid lock therefore
produces the same bytes and lock fingerprint.

The lock intentionally excludes active Exports, CapabilityBindings, Actions,
Tools, Plugins, contributions, and ordinary composition-only Options. If one of
those choices acquires another package—such as a selected Action's host Tool—the
new PackageInstance appears in the lock naturally.

## Verification and invalidation

Resolution reads the root project's `ngin.lock` before selecting releases. Each
consumer receives its recorded version and source binding. A newer compatible
release can appear in discovery without changing a locked build. If a pin is
unavailable or violates an authored range, the command fails.

`ngin package lock` resolves every declared workspace profile and writes the
document only after all profiles succeed. Existing sections retain their pins.
A build can select a profile by name or by matching its effective selection.
An undeclared locked selection fails with the available profile names.
`ngin package update-lock` explicitly solves against the current catalog and
atomically replaces the lock on success. Pass `--profile release` to update
only that section of an existing lock. Both writers accept `--output FILE`.
`package verify-lock` verifies all declared profiles by default and accepts
`--profile NAME` for a single section.
Regenerate locks from earlier formats with `package update-lock`.

A project lock includes host packages introduced by all selected tooling.
Build, run, and action commands verify each instance they consume against that
lock. An unused analyzer can remain locked during a build. A new or changed
consumed instance fails verification. An explicitly named lock must exist.

Whole-lock verification (`ngin package verify-lock`) resolves every selected context using the pins and compares its derived lock with
the stored lock. Failures identify the package and exact changed field, such as
provider version, revision, integrity, artifact identity, compatibility, or
artifact Options. Added and removed packages are reported separately.

Locked CI enables both `requireIntegrity` and `requireHermetic`. A system package
or mutable external installation is reported honestly as non-hermetic and fails
that policy; NGIN does not turn it into a reproducible result merely because it
has been named in a lock.

Composition verification compares the separately stored composition
fingerprint. Consequently, changing an active Export or Action without changing
the dependency closure leaves the dependency lock byte-stable while changing
the composition fingerprint. Changing an artifact Option changes the
PackageInstance and invalidates the lock.
