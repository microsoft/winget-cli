---
author: Majkey25 @Majkey25, OpenAI Codex <Codex>
created on: 2026-12-19
last updated: 2026-12-19
issue id: 1118
---

# Import a package list from an HTTPS URL

For [#1118](https://github.com/microsoft/winget-cli/issues/1118).

## Abstract

Let `winget import` read a package list directly from an HTTPS URL. The client downloads the list into memory and passes it through the same parser and package selection workflow as a local file.

## Inspiration

A team can keep its development tools in a versioned `winget export` file. Today every new team member has to download the file, choose a local path, run the import and clean up the file. Passing the URL directly to WinGet 1.30.320 produces a file lookup error.

```text
> winget import https://example.invalid/packages.json --disable-interactivity
File does not exist: https://example.invalid/packages.json
```

## Solution Design

### Reading the list

Accept a direct HTTPS URL wherever `import` accepts its required argument, including the positional form, `-i` and `--import-file`. A URL may point to a resource without a file extension. The response body must contain the package list. WinGet will not rewrite repository links or extract JSON from HTML.

1. In `ImportCommand::ExecuteInternal`, replace `Workflow::VerifyFile` with `Workflow::VerifyFileOrUri` for `ImportFile`. Its default scheme list permits HTTPS. It delegates local paths to the existing file checks. Keep the existing file stream for local paths, including UNC paths.
2. In `ReadImportFile`, use `Utility::IsUrlRemote` to select the download path after verification. Follow the stream download pattern in `OpenConfigurationSet`. Use `Utility::DownloadToStream` with the command's progress callback and the existing proxy and redirect policies. Never retry a failed URL as a file path.
3. Use a bounded stream buffer that throws a distinct size-limit error before a write would exceed 4 MiB. Enable exceptions on the destination stream for `std::ios::badbit` and `std::ios::failbit` so a failed write stops the transfer. The downloader does not check the stream state after each write. Count actual bytes regardless of `Content-Length`. On any error discard the buffer. As in `DownloadInstallerFile`, treat an empty `DownloadResult::Sha256Hash` as cancellation and return `E_ABORT` even if the buffer contains valid JSON. A successful zero-byte transfer has a hash and should proceed to JSON validation.
4. Factor the parsing portion of `ReadImportFile` into a helper taking an input stream. Read the downloaded stream from its beginning. Keep `Json::parseFromStream`, `PackagesJson::TryParseJson`, empty list handling and `--ignore-versions` common to both paths.
5. Before opening any sources, reject the entire remote collection if any parsed package has nonempty `InitialOverrideArgs` or `InitialCustomSwitches`. The version 2.0 parser reads these from `InitialOverrideArguments` and `InitialCustomSwitches`. Version 1.0 does not populate them. These values become installer arguments in `GetSearchRequestsForImport`. Silently dropping them could change the requested installation. Users who need them can download the file, review it and import it locally.
6. Continue with `OpenSourcesForImport`. Match sources by type and identifier against configured sources. The list cannot register a new source. Keep package selection, agreements, installer verification and installation unchanged.

### Behavior

| Input or mode | Expected result |
| --- | --- |
| Local file, missing path or directory | Keep existing path checks, errors and local installer arguments. |
| HTTPS, interactive | Download once and process the list using the usual agreement prompts. |
| HTTPS, `--no-vt` | Keep the same prompts with plain text output. |
| HTTPS, `--disable-interactivity` | Add no prompts. Keep the existing rules for required agreements. |
| HTTPS, `--proxy` or `--no-proxy` | Apply the selected proxy behavior to the list download as well. |
| HTTP or a redirect from HTTPS to HTTP | Reject the input or redirect before reading an insecure response body. |
| Download failure, cancellation or size limit exceeded | Stop before parsing. Do not open package sources or install packages. |
| HTML page, empty body, malformed JSON or unknown schema | Report the same validation error as for a local file with those contents. |
| Remote list with parsed installer arguments | Reject the entire list even with `--ignore-unavailable`. |
| Valid list | Preserve `--ignore-versions`, `--ignore-unavailable` and `--no-upgrade`. |

### Other surfaces

The existing package list schemas 1.0 and 2.0 apply. No manifest fields change, so publishers, `winget-create`, `winget-cli-restsource` and the `winget-pkgs` validation pipeline need no updates. The change adds no settings, policy, COM interfaces or PowerShell cmdlets. The `import` command still does not expose `--silent`. Other commands, including `export` and `configure`, keep their existing behavior.

### Validation plan

- In `ImportFlow.cpp`, pass equivalent local and in-memory lists through both schema versions. Compare versioned requests with and without `--ignore-versions`. Also check scope in a version 2.0 list.
- With and without a declared length, accept valid JSON padded to exactly 4 MiB and stop at the first write that would exceed the limit by one byte. Verify that the size error differs from cancellation. Simulate cancellation immediately after a complete JSON document is written. Assert that neither failure reaches source discovery.
- Cover both installer argument fields in a later package and verify that no earlier package starts installing. Keep the existing local argument tests passing.
- In `ImportCommand.cs`, serve a test list from the local HTTPS test server and run each argument form. Cover an HTTPS redirect, a downgrade, HTTP 404, a repository HTML page and a missing source. Use the test source and test packages only.

## UI/UX Design

Update the localized argument description in `winget import --help`.

```text
  -i,--import-file             Local file or HTTPS URL describing the packages to install
```

These equivalent commands show the usual import output once the list is downloaded.

```powershell
winget import https://example.org/team/packages.json
winget import -i https://example.org/team/packages.json
winget import --import-file https://example.org/team/packages.json
```

Proposed English diagnostics for remote inputs follow.

```text
> winget import http://example.org/team/packages.json
Uri scheme not supported: http://example.org/team/packages.json

> winget import https://example.org/team/large.json
The remote package list exceeds the 4 MiB limit.

> winget import https://example.org/team/custom.json
The remote package list includes installer arguments. Download and review the file before importing it locally.
```

## Capabilities

### Accessibility

Use the existing progress reporter and localized text resources. Errors are readable without color or cursor movement.

### Security

> [!WARNING]
> Only import lists from publishers you trust. A publisher can change which packages a URL selects between runs. Prefer a link to a specific revision and keep credentials out of URLs, which can appear in command history and diagnostic logs.

Do not send package source or installer authentication headers with the list request. HTTPS protects the transfer. Existing checks still apply to each installer.

### Reliability

Finish downloading and validating the entire list before opening package sources. Preserve download errors and cancellation instead of reporting invalid JSON for partial transfers.

### Compatibility

Existing local scripts continue to work. A user with an older client can save the same list to a file and run the existing command. No fields or arguments are deprecated.

### Performance, Power, and Efficiency

The client downloads the list once per invocation and writes no temporary import file. The proposed limit bounds the response buffer. The parser needs additional memory for the JSON tree.

## Potential Issues

The 4 MiB cap and the restriction on installer arguments are proposed policy choices for review. The cap allows roughly 16,000 entries at 256 bytes each before source metadata. Larger lists and lists with installer arguments require a local import. A web page displaying a file may look like a direct link, so documentation should show how to select the raw file.

## Future considerations

Reading JSON from standard input would let callers supply the output of another process. That requires separate decisions about prompts and input ownership. This proposal covers URLs only.

## Resources

- [Maintainer guidance on the stream download and scope](https://github.com/microsoft/winget-cli/issues/1118#issuecomment-5096721316)
- [Import command](../windows/package-manager/winget/import.md)
- [Package list schema 1.0](../../schemas/JSON/packages/packages.schema.1.0.json) and [schema 2.0](../../schemas/JSON/packages/packages.schema.2.0.json)
- [Import workflow](../../src/AppInstallerCLICore/Workflows/ImportExportFlow.cpp), [configuration workflow](../../src/AppInstallerCLICore/Workflows/ConfigurationFlow.cpp) and [shared downloader](../../src/AppInstallerCommonCore/Downloader.cpp)
