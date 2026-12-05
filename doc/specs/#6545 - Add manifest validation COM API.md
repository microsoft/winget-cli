---
author: Kaleb Luedtke @Trenly, GitHub Copilot <Copilot>
created on: 2026-09-21
last updated: 2026-12-04
issue id: 6545
---

# Add manifest validation COM API

For [#6545](https://github.com/microsoft/winget-cli/issues/6545)

## Abstract

This specification adds a Windows Package Manager COM API for validating caller-opened manifest
streams, including multi-file manifests. The API uses the same manifest parser and validation rules
as `winget validate`, while returning structured diagnostics that applications can inspect without
parsing command-line output.

The API is introduced in a new version of the
`Microsoft.Management.Deployment.WindowsPackageManagerContract`. It also exposes full, partial, and
schema-only validation modes so callers can select the level of validation appropriate for their
scenario.

## Inspiration

Applications that author, edit, or submit WinGet manifests need to validate those manifests before
using them. The `winget validate` command provides this functionality to command-line users, but COM
API callers do not have an equivalent operation. They must currently launch a separate process,
depend on a different interop layer, or duplicate validation behavior.

A COM API allows an application to validate manifests in process with its existing
`Microsoft.Management.Deployment` integration. Structured diagnostics also let the application
associate issues with fields and source locations, present errors in its own user interface, and
react to warnings without parsing localized console text.

## Solution Design

### Scope

The API validates:

- A caller-supplied YAML stream for one manifest or each document of a multi-file manifest.
- The manifest structure and values selected by the requested validation mode.

The API does not:

- Return the parsed manifest.
- Open files or enumerate directories on behalf of the caller. The caller opens each file and passes
  its stream to the API.
- Return or display dependency information.
- Download or inspect installer payloads.
- Add or change a `winget validate` command-line option.
- Change manifest schemas, settings, group policy, or WinGet Configuration behavior.

The `winget validate` command reports dependencies after successful parsing. Dependency reporting is
not part of the manifest validation result and is therefore not included in this API.

### API contract

The following API is added in a new version of
`Microsoft.Management.Deployment.WindowsPackageManagerContract`.

```idl
namespace Microsoft.Management.Deployment
{
    /// Specifies the set of manifest validation rules to apply.
    [contract(Microsoft.Management.Deployment.WindowsPackageManagerContract, <new contract version>)]
    enum ManifestValidationMode
    {
        /// Applies schema and semantic validation equivalent to winget validate.
        Full,

        /// Parses and populates the manifest without schema or full semantic validation.
        Partial,

        /// Validates manifest input and schema without populating the manifest or applying semantic validation.
        SchemaOnly,
    };

    /// Describes the outcome of manifest validation.
    [contract(Microsoft.Management.Deployment.WindowsPackageManagerContract, <new contract version>)]
    enum ManifestValidationResultStatus
    {
        /// The manifest passed according to the requested options.
        Success,

        /// The manifest produced only warnings and warnings are configured to fail validation.
        Warning,

        /// The manifest produced one or more errors.
        Error,
    };

    /// Specifies the severity of one manifest validation issue.
    [contract(Microsoft.Management.Deployment.WindowsPackageManagerContract, <new contract version>)]
    enum ManifestValidationIssueSeverity
    {
        Warning,
        Error,
    };

    /// One caller-supplied YAML manifest document.
    [contract(Microsoft.Management.Deployment.WindowsPackageManagerContract, <new contract version>)]
    runtimeclass ManifestValidationInput
    {
        ManifestValidationInput();

        /// Caller-opened stream containing one YAML manifest document, including any schema header.
        Windows.Storage.Streams.IInputStream Stream;

        /// Optional document identifier for diagnostics; never interpreted as a filesystem path.
        String DocumentName;
    };

    /// Options for manifest validation.
    [contract(Microsoft.Management.Deployment.WindowsPackageManagerContract, <new contract version>)]
    runtimeclass ValidationOptions
    {
        ValidationOptions();

        /// Gets or sets the validation mode. The default is Full.
        ManifestValidationMode Mode;

        /// Gets or sets whether warning-only diagnostics cause a Warning result.
        /// The default is true.
        Boolean TreatWarningsAsErrors;

        /// Gets or sets whether fields reserved for verified publishers are errors instead of warnings.
        /// The default is false.
        Boolean ErrorOnVerifiedPublisherFields;

        /// Gets or sets whether schema header issues are warnings instead of errors during Full validation.
        /// The default is true.
        Boolean SchemaHeaderValidationAsWarning;
    };

    /// A single manifest validation error or warning.
    [contract(Microsoft.Management.Deployment.WindowsPackageManagerContract, <new contract version>)]
    runtimeclass ManifestValidationIssue
    {
        /// A stable, non-localized identifier for the issue.
        String Code { get; };

        /// A human-readable description of the issue; localization is not guaranteed.
        String Message { get; };

        /// The severity of the issue.
        ManifestValidationIssueSeverity Severity { get; };

        /// The manifest field or context associated with the issue, if available.
        String Context { get; };

        /// The value associated with the issue, if available.
        String Value { get; };

        /// The caller-supplied source label associated with the issue, if available.
        String DocumentName { get; };

        /// The 1-based source line, or 0 when it is not available.
        UInt64 Line { get; };

        /// The 1-based source column, or 0 when it is not available.
        UInt64 Column { get; };
    };

    /// The result of manifest validation.
    [contract(Microsoft.Management.Deployment.WindowsPackageManagerContract, <new contract version>)]
    runtimeclass ManifestValidationResult
    {
        /// The validation outcome.
        ManifestValidationResultStatus Status { get; };

        /// The HRESULT corresponding to the validation outcome.
        HRESULT ExtendedErrorCode { get; };

        /// The errors and warnings produced by validation.
        Windows.Foundation.Collections.IVectorView<ManifestValidationIssue> Issues { get; };
    };

    [contract(Microsoft.Management.Deployment.WindowsPackageManagerContract, 1)]
    runtimeclass PackageManager
    {
        [contract(Microsoft.Management.Deployment.WindowsPackageManagerContract, <new contract version>)]
        {
            /// Validates caller-supplied manifest documents.
            ManifestValidationResult ValidateManifest(
                Windows.Foundation.Collections.IVectorView<ManifestValidationInput> manifests,
                ValidationOptions options);
        }
    };
}
```

The IDL `declare` block will include `IVector<ManifestValidationInput>`,
`IVectorView<ManifestValidationInput>`, `IVector<ManifestValidationIssue>`, and
`IVectorView<ManifestValidationIssue>` so the collections can be marshalled.

`ManifestValidationInput` and `ValidationOptions` are activatable for both in-process and
out-of-process COM callers. The result and issue classes are created by Windows Package Manager and
are not independently activatable.

### Manifest input

`manifests` is separate from `ValidationOptions` because it is the subject of the operation rather
than a validation policy. Each input contains a caller-opened `IInputStream` and an optional
`DocumentName` diagnostic label. The label is caller-supplied metadata, not a path: it is never
opened, resolved, or used to load additional data. An empty label means the document name is
unavailable. A caller may use a filename, such as `example.installer.yaml`, or an identifier, such as
`Installer Manifest` or `Version Manifest`. Callers should provide distinct labels when they need to
associate diagnostics with individual documents. Some diagnostics do not identify a particular
document and have an empty document name.

The caller is responsible for discovering files, opening them, and providing one stream per document.
The API reads each stream from its current position through end-of-stream and passes its bytes to the
native YAML parser. Each stream represents one YAML document; callers validating a multi-file manifest
must pass its documents as separate inputs. The API consumes but does not close or retain the
caller-owned streams. Callers must keep each stream valid until the synchronous call returns and must
not mutate the input collection or its entries during the call. A null stream fails with
`E_INVALIDARG`; an empty stream is passed to the parser and raises an
`APPINSTALLER_CLI_ERROR_INVALID_MANIFEST` exception. Failures while opening files occur in the caller;
failures while reading a supplied stream are surfaced as exceptions with the applicable HRESULT.
The API rejects invalid UTF-16 in `DocumentName`, including unpaired surrogates, with `E_INVALIDARG`.

The native YAML parser loads only the first document from each stream; subsequent YAML documents are
ignored and are not validated, even if they are malformed. A successful result therefore does not
indicate that trailing YAML documents in a stream are valid.

The parser determines input type from the supplied documents and their number.
`Full` and `Partial` require a single input to be a singleton, preview, or merged manifest, subject to
the native mode-specific restrictions, and multiple inputs to form a complete multi-file set.
`SchemaOnly` also accepts an individual version, installer, default locale, or locale manifest and
an incomplete multi-file set; it still performs applicable input integrity and consistency checks.

A null or empty input collection, or a null entry, fails with `E_INVALIDARG`. An empty stream is
passed to the parser and raises an `APPINSTALLER_CLI_ERROR_INVALID_MANIFEST` exception. A null
`ValidationOptions` is equivalent to a default-constructed `ValidationOptions`, so the operation
uses `Full` mode and the default values listed below.

### Validation modes

The modes map to existing native manifest parser behavior.

| Validation stage | Full | Partial | SchemaOnly |
|---|---:|---:|---:|
| Validate manifest input and applicable multi-file consistency | Yes | Yes | Yes |
| Require a complete multi-file set | Yes | Yes | No |
| Validate against the JSON schema | Yes | No | Yes |
| Populate the native manifest model | Yes | Yes | No |
| Apply parser and field-processing diagnostics | Yes | Yes | No |
| Apply full semantic validation | Yes | No | No |
| Validate the YAML schema header | Yes | No | No |

`Full` is the default and matches the validation level used by `winget validate`. It is the
appropriate mode when deciding whether a manifest is ready for submission.

`Partial` performs the validation needed while reading and populating a manifest, but it intentionally
omits schema and full semantic validation. A successful partial result does not mean that the manifest
would pass `winget validate`.

`SchemaOnly` validates input integrity and JSON schema conformance. It returns before populating the
manifest model and before semantic or schema-header validation.

### Validation options

| Property | Default | Behavior |
|---|---:|---|
| `Mode` | `Full` | Selects the validation stages described above. |
| `TreatWarningsAsErrors` | `true` | Controls whether warning-only diagnostics produce a `Warning` result and warning HRESULT. It does not change issue severity. |
| `ErrorOnVerifiedPublisherFields` | `false` | Reports use of verified-publisher-only fields as errors instead of warnings. It applies when the manifest model is populated in `Full` and `Partial` modes and has no effect in `SchemaOnly` mode. |
| `SchemaHeaderValidationAsWarning` | `true` | Reports schema-header issues as warnings instead of errors. Schema headers are evaluated only in `Full` mode. |

The defaults reproduce the relevant `winget validate` behavior: full validation, schema-header issues
reported as warnings, and warning-only validation treated as unsuccessful unless the caller opts out.

### Installer payload validation

The native parser has an option named `InstallerValidation`, but it is not exposed by this API. That
option is not general installer or manifest validation. It only applies to MSIX and MSIX bundle
installers and may read or download each unique installer payload with up to three download attempts.
It compares package metadata with manifest values including `SignatureSha256`, `PackageFamilyName`,
package version, and `MinimumOSVersion`.

Exposing that behavior on `ValidationOptions` would make a manifest-validation operation unexpectedly
perform network I/O and potentially download large files, while doing nothing for EXE, MSI, portable,
and other installer types. A future API options may expose MSIX payload validation with a name and operation
contract that make its network, progress, cancellation, and cleanup behavior explicit.

### Result behavior

The result contains the structured issues surfaced by the native validator before termination. Some
input errors stop validation before later stages run, so fixing them and validating again may reveal
more issues. An absent issue does not establish that its validation stage ran or passed. Issues retain
their original severity even when `TreatWarningsAsErrors` changes the overall result.

| Diagnostics | `TreatWarningsAsErrors` | Status | Extended error code |
|---|---:|---|---|
| None | Either | `Success` | `S_OK` |
| Warnings only | `false` | `Success` | `S_OK` |
| Warnings only | `true` | `Warning` | `APPINSTALLER_CLI_ERROR_MANIFEST_VALIDATION_WARNING` |
| One or more errors, with or without warnings | Either | `Error` | `APPINSTALLER_CLI_ERROR_MANIFEST_VALIDATION_FAILURE` |

`Code` is a stable, non-localized string identifier. For native validation issues it is derived from
the native manifest error identifier, such as `RequiredFieldMissing` or `InvalidFieldValue`; the API
also defines codes for input failures described below. A string is used instead of a WinRT enum so a
new diagnostic does not require a new COM contract before callers can receive it. Callers should use
`Code` for programmatic decisions and treat unknown codes as valid future values.

`Message` is human-readable and intended for display, but localization is not guaranteed. Native
validation messages are currently in English; parser messages may have different sources. Callers
must not parse the message or use it as a stable identifier.

The implementation must distinguish failures at their source rather than infer their cause from an
empty native issue collection:

- Malformed YAML identified by the YAML loader returns an error result with one `ManifestParseError`
  issue, the available parser message, the failing input's diagnostic label, empty context/value
  fields when unavailable, and line or column set to zero when unavailable.
- An unsupported manifest version and other unstructured native manifest failures raise exceptions
  with their native HRESULTs. They are not labeled as YAML parse errors.
- Invalid arguments and unexpected failures raise exceptions with their applicable HRESULTs. They do
  not return a validation result.

The COM adapter reads each supplied stream, loads its YAML using the existing native YAML parser,
retains its schema header and diagnostic label, and passes the resulting documents together to the
native manifest parser. It identifies YAML syntax failures before they are wrapped as generic
`ManifestException` instances. No changes to the native YAML parser's document-loading behavior are
required.

### Processing flow

```text
ValidateManifest(manifests, options)
            |
            +-- Validate arguments
            |
            +-- Map ValidationOptions to native ManifestValidateOption
            |
            +-- Read and parse supplied streams, preserving failure kinds
            |
            +-- Apply selected validation mode
            |
            +-- Convert native diagnostics to ManifestValidationIssue
            |
            +-- Apply warning policy to result status and HRESULT
            |
            +-- Return ManifestValidationResult
```

The implementation captures native `ValidationError` objects directly. It does not parse the
human-readable validation message or serialize and parse the existing JSON diagnostic format.
It enables native `ThrowOnWarning` regardless of `TreatWarningsAsErrors`, catches the resulting
warning-only `ManifestException`, and captures its diagnostics. The caller's warning policy is applied
only after diagnostics are captured; otherwise the native parser discards warning-only diagnostics.

The operation is synchronous and performs CPU-bound validation without meaningful progress stages.
It should not be invoked on a UI thread that is required to remain responsive. The API does not report
progress or provide cancellation.

### Other product surfaces

#### Command-line interface

There is no CLI behavior change. `winget validate` continues to use full validation and its existing
warning behavior and dependency reporting.

#### PowerShell

No PowerShell cmdlet is added or changed by this specification. PowerShell callers may consume the COM
API through the projected `Microsoft.Management.Deployment` types.

#### Manifest schema and validation pipeline

No manifest schema changes are required. The winget-pkgs validation pipeline is not changed because
the API reuses existing parser and validation behavior.

#### Settings, policy, and configuration

No settings, group policy, or WinGet Configuration changes are required.

### Validation

Automated tests will cover:

- Valid singleton and multi-file manifest streams, including schema headers and diagnostic labels.
- Individual component files and incomplete multi-file sets accepted in `SchemaOnly` but rejected
  when the selected `Full` or `Partial` mode requires a complete manifest.
- Null or empty input collections, null entries or streams, empty streams, malformed YAML, invalid
  `DocumentName` strings, and unsupported manifest versions, with the specified distinct outcomes.
- A valid first document followed by another or a malformed trailing document: return the result for
  the first document only, without reporting diagnostics for the trailing document.
- Caller-owned streams are consumed through end-of-stream but remain open after validation.
- A stream read failure is surfaced as an exception with its applicable HRESULT.
- Stream bytes and line breaks preserved through loading by the native parser.
- Filename and descriptive document labels preserved in applicable diagnostics, and unlabeled
  diagnostics for errors not associated with a particular document.
- Null options equivalent to default-constructed options.
- Behavioral differences among `Full`, `Partial`, and `SchemaOnly`.
- Warning-only diagnostics with `TreatWarningsAsErrors` enabled and disabled.
- Schema-header warning and error behavior.
- Verified-publisher field warning and error behavior.
- An early input-consistency failure that prevents later validation stages from running.
- Multiple diagnostics with code, severity, context, value, document name, line, and column data.
- Input and options activation, collection marshalling, and validation through supported in-process
  and out-of-process activation paths.
- A diagnostic label naming a file is treated only as metadata: validation reads only the supplied
  stream and never opens a file based on the label under either activation model.

Tests will assert stable codes, severity, status, HRESULT, and source metadata. They will not rely only
on message text.

## UI/UX Design

The COM API does not display UI or write to the console. The caller decides how to present the
structured result.

The following C# example opens a singleton manifest as the caller, passes its stream for full
validation, and displays each issue:

```csharp
var packageManager = new PackageManager();
StorageFile file = await StorageFile.GetFileFromPathAsync(manifestPath);
using var stream = await file.OpenAsync(FileAccessMode.Read);
var manifests = new List<ManifestValidationInput>
{
    new ManifestValidationInput
    {
        Stream = stream,
        DocumentName = file.Name,
    },
};
var options = new ValidationOptions
{
    Mode = ManifestValidationMode.Full,
    TreatWarningsAsErrors = true,
    ErrorOnVerifiedPublisherFields = false,
    SchemaHeaderValidationAsWarning = true,
};

ManifestValidationResult result =
    packageManager.ValidateManifest(manifests.AsReadOnly(), options);

foreach (ManifestValidationIssue issue in result.Issues)
{
    Console.WriteLine(
        $"{issue.Severity} {issue.Code}: {issue.Message} " +
        $"({issue.DocumentName}:{issue.Line}:{issue.Column})");
}

if (result.Status != ManifestValidationResultStatus.Success)
{
    Console.Error.WriteLine(
        $"Manifest validation did not succeed: 0x{result.ExtendedErrorCode.HResult:X8}");
}
```

A caller that wants warnings for display without making validation unsuccessful sets
`TreatWarningsAsErrors` to `false`. The warning issues remain in `Issues`, while `Status` is
`Success` and `ExtendedErrorCode` is `S_OK`.

## Capabilities

### Accessibility

The API has no built-in visual interface. Structured issue severity, code, message, and source
location let callers build accessible experiences without extracting meaning from color, formatting,
or console control sequences. Human-readable messages remain available for screen readers and other
assistive technology.

### Security

The caller is responsible for opening each file and supplying its stream. The API accepts streams,
not paths, and reads only the bytes exposed by those caller-supplied streams. It does not open files,
resolve the `DocumentName` label, or follow references in the manifest to read other files. This
prevents the out-of-process server from using its filesystem access to open a file on the caller's
behalf. The stream contents and caller-supplied labels are untrusted.

Validation does not execute a manifest, install a package, contact a package source, or inspect
installer payloads. In particular, the MSIX-only native installer payload validation option is not
exposed, preventing an ordinary manifest-validation call from causing unexpected downloads.

Callers should treat manifest values and diagnostic text as untrusted data when displaying or logging
them.

### Reliability

The API reuses the same native parser and validation rules as the CLI instead of implementing a second
validator. This keeps validation results consistent across entry points.

Structured native diagnostics are copied into WinRT result objects, so their lifetime does not depend
on a native exception or parser object. Failures that prevent validation are surfaced as exceptions
rather than success-shaped results.

The result applies to the bytes read from the supplied streams during the call, not to subsequent
changes to the underlying files or to the input objects. Each stream is consumed from its current
position through end-of-stream. Callers that supply multiple files are responsible for opening and
coordinating their streams if they require a consistent set.

### Compatibility

The API is an additive change in a new contract version. Existing COM API and CLI callers are
unaffected. The default options match `winget validate` where the surfaces overlap.

Diagnostic codes are strings so older clients can receive issues introduced by newer Windows Package
Manager versions. Callers must tolerate unknown codes and enum values according to normal WinRT
versioning practices.

`Partial` and `SchemaOnly` are explicitly weaker than full CLI validation. Their names and
documentation distinguish successful parsing or schema conformance from submission readiness.

### Performance, Power, and Efficiency

Validation reads and marshals each input stream and performs CPU-bound YAML, schema, and semantic
validation synchronously. Reading a stream may also block; callers should invoke the API off a UI
thread when responsiveness is important.

No installer payload is downloaded. Issues surfaced before termination are returned, but an early
failure can prevent later checks from running.

## Potential Issues

- Callers may incorrectly interpret `Partial` or `SchemaOnly` success as equivalent to
  `winget validate` success. Documentation and enum descriptions must clearly identify `Full` as the
  submission-readiness mode.
- `TreatWarningsAsErrors` changes the overall result but does not promote individual warning severity.
  Callers must use `Status` to decide whether the requested validation policy passed.
- Messages can change between releases and are not guaranteed to be localized. Callers must use
  `Code`, not `Message`, for programmatic behavior.
- New diagnostic codes can appear without a new COM contract. Callers must tolerate unknown strings.
- The API is synchronous and has no cancellation mechanism.
- Very large manifests or sets containing many documents may take longer and consume more memory
  than typical manifests, particularly when read and copied across process boundaries.
- `ManifestValidationInput` and `ValidationOptions` require new production, development, and in-process
  activation identifiers and registration entries. Missing registration on any deployment path would
  make activation fail even if the method exists in metadata.

## Future considerations

- Add a separately named MSIX payload-validation API with explicit download, progress, cancellation,
  authentication, proxy, and cleanup behavior.
- Add an API that returns a parsed, immutable manifest model in addition to validation diagnostics.
- Add PowerShell cmdlets that wrap the COM API if a first-class PowerShell authoring scenario is
  needed.
- Add filtering or categorization if the number and types of diagnostics expand substantially.

## Resources

- [`winget validate` command documentation](https://learn.microsoft.com/windows/package-manager/winget/validate)
- [Windows Package Manager manifest documentation](https://learn.microsoft.com/windows/package-manager/package/manifest)
- [`ValidateCommand.cpp`](../../src/AppInstallerCLICore/Commands/ValidateCommand.cpp)
- [`ManifestCommon.h`](../../src/AppInstallerCommonCore/Public/winget/ManifestCommon.h)
- [`ManifestValidation.h`](../../src/AppInstallerCommonCore/Public/winget/ManifestValidation.h)
- [`YamlParser.cpp`](../../src/AppInstallerCommonCore/Manifest/YamlParser.cpp)
- [`PackageManager.idl`](../../src/Microsoft.Management.Deployment/PackageManager.idl)
