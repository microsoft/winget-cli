---
author: Kaj Kowalski @kjanat, AI assistance
created on: 2026-12-28
last updated: 2026-12-29
issue id: 184
---

# JSON output for WinGet queries

For [#184](https://github.com/microsoft/winget-cli/issues/184)

## Abstract

Add a `--json` flag to six query commands. Each command writes one JSON value to standard output with two-space indentation. Warnings and errors go to standard error. WinGet omits empty optional strings.

## Inspiration

Scripts that read console tables can lose package identifiers when the terminal is narrow. Column headings also vary with the display language. A JSON option lets callers use the executable directly from any shell.

## Solution Design

Use the existing command parser, query workflows, and JSON channel in the reporter. Build the result from package data before applying table formatting. Keep the existing filters, sorting, version selection and exit codes.

| Command with `--json`                    | Result                                                                                                                                                                                       |
| ---------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `search`                                 | An array of packages with `Id`, `Name`, `Version` and, when available, `Source`, `MatchField` and `MatchValue`.                                                                              |
| `list`                                   | An array with `Id`, `Name`, `InstalledVersion` and `IsUpdateAvailable`. Include `Source` and `AvailableVersion` when known. Use `--details` for local identifiers and installation metadata. |
| `upgrade` or `list --upgrade-available`  | An array of available upgrades. `RequiresExplicitUpgrade` and `BlockedByPin` distinguish groups that appear in separate tables.                                                              |
| `show`                                   | A package object with localized details and the selected installer, including its dependencies. `Installer` is null if no installer applies.                                                 |
| `show --versions` or `search --versions` | An array of versions with an optional `Channel`.                                                                                                                                             |
| `source list`                            | An array of sources with `Name`, `Argument`, `Type`, `Identifier`, `TrustLevel`, `Explicit` and `Priority`.                                                                                  |
| `features`                               | An array with `Name`, `Enabled`, `Property` and `Link`.                                                                                                                                      |

WinGet rejects `--json` on upgrade operations that would install packages. Help remains text. JSON queries run without interactive prompts. Users must resolve any required source agreements before running a query or explicitly accept them.

This change leaves manifests, package validation, settings, COM interfaces and PowerShell cmdlets unchanged.

## UI/UX Design

For a query with no matching packages, `winget search --id Missing.Package --exact --json` writes the following array and returns the existing no-match exit code.

```json
[]
```

To select installed package IDs in PowerShell, run `(winget list --json | ConvertFrom-Json).Id`.

## Capabilities

### Accessibility

Scripts and assistive tools can read named properties without inferring column boundaries.

### Security

The output omits authentication arguments and request headers. Treat package metadata as untrusted text.

### Reliability

Check the process exit code before consuming results. A failed operation may produce no JSON. A successful query with no items returns an empty array. Warnings about partial results go to standard error.

### Compatibility

Commands keep their existing output without the flag. Consumers should ignore additional properties and handle missing optional values.

### Performance, Power, and Efficiency

The reporter writes the complete result once. Memory use grows with the number of returned items. Use `--count` on searches to limit results.

## Potential Issues

A search across several sources can succeed with partial results. A caller that discards standard error can miss the warning.

## Future considerations

Additional commands can opt in by defining their result properties and testing the output against representative queries.

## Resources

- [WinGet command reference](../windows/package-manager/winget/index.md)
- [Structured output design discussion](https://github.com/microsoft/winget-cli/pull/6534)
