---
title: Project manifest reference
description: Exact product-first structure for .nginproj executable and library manifests.
---

# Project manifest reference

A `.nginproj` describes exactly one physical product. The root is `Executable`
or `Library`; there is no generic wrapper and no root `Type` attribute.

## Roots

```xml
<Executable Name="App" Version="1.0.0">
  <Uses>
    <Package Name="NGIN.Base" Version="0.1" />
  </Uses>
  <Build>
    <Source Include="src/**/*.cpp" />
  </Build>
</Executable>
```

```xml
<Library Name="Math" Version="1.0.0" Kind="Static">
  <Build>
    <Source Include="src/**/*.cpp" />
    <Header Include="include/**/*.hpp" Visibility="Public" />
    <IncludeDirectory Path="include" Visibility="Public" />
  </Build>
</Library>
```

`Library` requires `Kind="Static|Shared|Interface|Plugin"`. Run, Test, and
Benchmark are invalid under a Library. Interface libraries cannot contain
compiled sources.

## Uses

```xml
<Uses>
  <Package Name="Example.Security" Version="3.2">
    <Library Name="TLS" />
  </Package>
  <Project Path="../Math/Math.nginproj" />
  <Capability Name="NGIN.Net.TLS" Version="1" />
</Uses>
```

Omitting typed export children selects package defaults. Versions are
compatibility requests; exact and bounded interval forms are also available.

On a library, `<Uses>` accepts `Visibility="Private|Public|Interface"` on
both `Project` and `Package`. Private is the default. Public dependencies
supply usage requirements to the library and its consumers. Interface
dependencies supply them to consumers. Native project references become
CMake target links in one build, including transitive static link requirements.

## Build

The default source set includes C and C++ files under `src/`. An
`Include` adds matches to that set. `Remove` subtracts matches and `Update`
changes their settings. Headers, modules and resources use the same rules.
For an exhaustive build list, write `<Build Conventions="false">`.
To make only the source list exhaustive, disable `NGIN.Cxx.Sources` with
`<Convention Name="NGIN.Cxx.Sources" Enabled="false"/>` in Build.

Build contains repeated typed items such as `Language`, `Source`, `Header`,
`CxxModule`, `Resource`, `IncludeDirectory`, `Define`, `CompileOption`,
`LinkOption`, and `PrecompiledHeader`. Paths are relative to the manifest.

## Conditions

`When` is additive and shallow:

```xml
<When OS="windows" Architecture="x64">
  <Uses><Package Name="Example.Windows" Version="1" /></Uses>
  <Build><Define Name="EXAMPLE_WINDOWS" /></Build>
</When>
```

Attributes in one block are ANDed and every matching block contributes. Nested
When, arbitrary expressions, priority, and specificity winners do not exist.

## Generation and tooling

```xml
<Generate Using="NGIN.Reflection.MetaGen/ReflectionCodegen" Version="0.1">
  <Header Include="src/**/*.hpp" />
</Generate>
<Tooling>
  <Analyze Using="NGIN.Tooling.ClangTidy/Analyze" />
  <Format Using="NGIN.Tooling.ClangFormat/Format" />
</Tooling>
```

## Run, Test, and Benchmark

```xml
<Run Name="server" Default="true" WorkingDirectory="content">
  <Argument>--server</Argument>
  <Environment Name="LOG_LEVEL" Value="debug" />
</Run>
<Test Name="unit" Timeout="60" />
<Benchmark Name="render" Timeout="120" Repetitions="5" WarmupSeconds="2" />
```

An executable receives an implicit default Run. Multiple explicit Runs require
one default.

## Stage and Publish

```xml
<Stage>
  <File From="config/app.cfg" To="config/app.cfg" />
  <Directory From="content" To="content" />
</Stage>
<Publish>
  <Archive Name="portable" Format="zip" Output="dist/app.zip" />
</Publish>
```

Use `ngin validate`, `ngin format --check`, and `ngin inspect --effective` to
verify authored structure and normalized facts.

## Published binary dependencies

A binary library pins each installed link dependency to the release used
during its build. To support additional releases, declare the compatible
series on the library that makes the promise.

```xml
<Publish>
  <CompatibleDependency Name="Base" Version="1" />
  <Archive Name="sdk" Format="zip" Output="dist/sdk.zip" />
</Publish>
```

The build's selected Base version must fall in that series. Consuming the SDK
checks the dependency constraints, artifact options and recorded ABI fields
during package resolution. Header-only interfaces omit the binary ABI record.
