# Compressed native resources

Native resource collections can opt into independent, build-time compression. The
initial consumers are manifest and package-import JSON schemas. Original JSON and
the canonical `.rc` mappings stay readable and unchanged.

## Adding a collection

Use a custom-build item for a dedicated file-backed resource script, and include
its source payloads in the dependency list:

```xml
<ItemGroup>
  <CustomBuild Include="Payloads.rc">
    <CompressionPreprocess>None</CompressionPreprocess>
  </CustomBuild>
  <CompressedResourceInput Include="Payloads\**\*" />
</ItemGroup>
```

`None` compresses arbitrary bytes. `Json` first validates UTF-8 JSON and removes
only whitespace outside strings; it does not change number representations or
remove descriptions. Do not select `Json` for a collection containing non-JSON payloads.
Empty payloads are rejected. Only simple, single-line declarations with literal
file paths are supported; resource path macros and resource flags are rejected.
Inline `BEGIN` data in a `None` collection is left uncompressed, so its callers
must continue using the raw resource API. Resource scripts must be UTF-8 or
BOM-marked UTF-16.

`Directory.Build.targets` imports the shared integration for native projects.
Visual Studio's native custom-build tracking includes the original resource
script, payload dependencies, generator/helper, and imported build files. Output
paths are isolated under `$(IntDir)CompressedResources\$(MSBuildProjectName)`.
Generated `.rc` files retain resource names, types, language directives, and header
references, but point at packed payloads. An output list detects deleted payloads
and supports Clean; regeneration removes obsolete payloads. No generated files
belong in source control.

## Format and loading

Each payload is an independent Windows Compression API **MSZIP buffer-mode**
stream (`COMPRESS_ALGORITHM_MSZIP`, numeric value 2). It is not a ZIP, cabinet,
gzip, or raw-deflate file. The API supplies framing and uncompressed-size
information; there is no WinGet-specific container. The generator verifies each
payload by decompressing it and comparing the preprocessed bytes.

Call `Resource::GetResourceAsDecompressedBytes` to obtain owned bytes. Existing
`GetResourceAsBytes` and `GetResourceAsString` still expose unmodified resource
storage; they never guess whether a payload is compressed. JSON schemas use
`JsonSchema::LoadResourceAsSchemaDoc`, which keeps the decoded buffer alive
through parsing. Missing/corrupt resources and invalid JSON propagate errors.

Changing the compression format requires coordinated generator/runtime changes
and interoperability tests. There is no decompression cache or disk extraction.

## Validation and troubleshooting

Run the dependency-free generator tests with Windows PowerShell:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\src\targets\Test-CompressedResources.ps1
```

To also verify the identifiers in compiled `.res` tables, pass
`-ResourceCompiler` with the Windows SDK `rc.exe` path. This compiles isolated
temporary fixtures, not product projects, and catches RC quoting/casing changes
that generated-text checks alone cannot detect.

Pass `-MSBuild` with the Visual Studio `MSBuild.exe` path to also test the
automatic RC tracking reset. These tests invoke only empty targets in an
isolated temporary project; they do not build product projects.

After building `AppInstallerCLITests`, run:

```powershell
& .\src\x64\Release\AppInstallerCLITests\AppInstallerCLITests.exe '[resources],[ManifestValidation],[ManifestCreation],[PackageCollection],[PackageVersionDataManifest]'
```

The test project sets `CompressedResourceTestOriginals` to embed unmodified
source resources alongside the compressed copies, under `ORIGINAL_<TYPE>`.
These are unquoted uppercase RC identifiers; quoting a user-defined resource
type stores literal quotation marks in its name and prevents ordinary lookups.
Tests enumerate the schema resource IDs and compare parsed JSON trees without
requiring the source checkout at test runtime. Production projects do not embed
these test-only originals.

The selection also runs existing behavioral tests against the production
compressed resource types, not the test-only originals:

| Existing tests | Schema-validation coverage |
| --- | --- |
| `ValidateGoodManifestAndVerifyContents_*` in `YamlManifest.cpp` | Sets `FullValidation = true` for singleton and four multi-file types across all 12 supported stable versions, including 1.30 (`latest`): all 60 versioned manifest schemas. |
| `ReadGoodManifests` and `ReadBadManifests` in `YamlManifest.cpp` | Enables full validation through `TestManifest`; covers preview-schema acceptance and rejection, including missing-property and pattern diagnostics. |
| `PackageCollection_Read_SingleSource_1_0` and `PackageCollection_Read_SingleSource_2_0` in `PackageCollection.cpp` | Calls `PackagesJson::TryParseJson`, which loads, populates, and validates against the corresponding embedded package-import schema. |
| `PackageCollection_Read_SchemaValidationFail`, `PackageCollection_Read_SchemaValidationFail_Id`, and `PackageCollection_Read_BadTimeStamp` | Checks schema-validation failures and diagnostics using package-import schema 1.0. |

Together these exercise actual validation with all 63 embedded schemas; the
resource parity tests separately check decoding and JSON equivalence.

Each generated collection contains `resources.json` with source paths and
original/preprocessed/compressed sizes. Inspect it when diagnosing missing
resources or measuring savings. A packing failure removes the success stamp and
fails the custom build; there is no raw-JSON fallback. `-TouchOutputs` is used by
native custom-build tracking to make declared output timestamps current after a
successful invocation. Standalone generator runs avoid rewriting unchanged
payloads and resource scripts.

The C# helper is compiled by Windows PowerShell's `Add-Type`. Compilation
temporarily clears the inherited native `LIB` search path and restores it
afterward, including on failure. Native toolset directories are not needed for
the helper's framework assembly references; missing native directories must not
prevent its compilation. C# compilation errors still fail generation.

When switching from original resource scripts to generated scripts, the build
automatically resets the project's `rc.*.tlog` files if they still contain an
original script as a tracked root. This runs before native build initialization,
skips design-time builds, and leaves current tracking and non-RC logs untouched.
RC recreates the logs on the next resource compilation; this can also cause a
relink, but does not require a full C++ rebuild. An original script listed only
as a dependency does not trigger a reset. Switching branches can trigger the
same reset again if obsolete roots return; no migration marker is needed.
