---
author: Kaj Kowalski @kjanat
created on: 2026-12-28
last updated: 2026-12-31
issue id: 184
---

# JSON output for WinGet queries

For [#184](https://github.com/microsoft/winget-cli/issues/184)

## Abstract

Add `--json` (short form `-j`) to six query commands. Each command writes one JSON value to standard output with two-space indentation. WinGet writes warnings and errors as a separate JSON object to standard error. WinGet omits empty optional strings.

## Inspiration

Scripts that read console tables can lose package identifiers when the terminal is narrow. Column headings also vary with the display language. A JSON option lets callers use the executable directly from any shell.

## Solution Design

Use the existing command parser, query workflows, and JSON channel in the reporter. Build the result from package data before applying table formatting. Keep the existing filters, sorting, version selection and exit codes.

| Command with `--json`                    | Result                                                                                                                                                                                       |
| ---------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `search`                                 | An array of packages with `Id`, `Name`, `Version` and, when available, `Source`, `MatchField` and `MatchValue`.                                                                              |
| `list`                                   | An array with `Id`, `Name`, `InstalledVersion` and `IsUpdateAvailable`. Use `--details` for installation metadata. `LocalId` appears only when it differs from `Id`.                         |
| `upgrade` or `list --upgrade-available`  | An array of available upgrades. `RequiresExplicitUpgrade` and `BlockedByPin` distinguish groups that appear in separate tables.                                                              |
| `show`                                   | A package object with localized details and the selected installer, including its dependencies. `Installer` is null if no installer applies.                                                 |
| `show --versions` or `search --versions` | An array with `Id`, `Version` and an optional `Channel`.                                                                                                                                     |
| `source list`                            | An array of sources with `Name`, `Argument`, `Type`, `Identifier`, `TrustLevel`, `Explicit` and `Priority`. `TrustLevel` is an array of flags.                                               |
| `features`                               | An array with `Name`, `Enabled`, `Property` and `Link`.                                                                                                                                      |

For `list` and `upgrade`, `InstalledSource` names the last recorded installation source when known. `UpgradeSource` identifies the source of the selected `AvailableVersion`. WinGet includes `InstalledArchitecture` when known, using lowercase names such as `x64` and `arm64`.

Each installed item has an `AvailablePackages` array. Each match includes its `Id`, its `Source` when known and a `Versions` array. Each version has a `Version` and an optional `Channel`. This list can include versions that the current channel or pin rules exclude from an upgrade.

For each source, `Data` contains the source's extra data as a string when present. `Updated` gives the last update time in UTC. WinGet omits it for sources that have never updated.

WinGet rejects `--json` on upgrade operations that would install packages. Help remains text. JSON queries run without interactive prompts. Users must resolve any required source agreements before running a query or explicitly accept them.

For ZIP packages, `Installer.Type` is `zip`. `NestedInstallerType` identifies the installer inside the archive. Each entry in `NestedInstallerFiles` includes a `RelativeFilePath` and, when defined, a `PortableCommandAlias`.

## UI/UX Design

In an interactive console that supports color, WinGet pipes the result through `jq -C -b .` if it finds `jq.exe` on `PATH`. Redirected output stays plain JSON. Set `NO_COLOR=1` or use `--disable-interactivity` to skip jq.

For a query with no matching packages, `winget search --id Missing.Package --exact --json` writes the following array and returns the existing no-match exit code.

```json
[]
```

To select installed package IDs in PowerShell, run `(winget list --json | ConvertFrom-Json).Id`.

## Capabilities

### Accessibility

Scripts and assistive tools can read named properties without inferring column boundaries.

### Security

The output omits authentication arguments and request headers. Treat package metadata as untrusted text. WinGet passes JSON to jq on standard input and only searches absolute directories on `PATH`. Elevated sessions skip jq.

### Reliability

Read standard output and standard error separately. A clean query leaves standard error empty. Otherwise, standard error contains one JSON object with one or both of these properties.

- `Warnings` lists messages in order. Each entry has a localized `Message` and, when available, a resource identifier in `Code` and the affected `Source`.
- `Error` contains a localized `Message` and the signed 32-bit `HResult` for the invocation.

Check the process exit code even when standard output contains a result. A search with no matches writes `[]` and reports the failure on standard error. A failed package lookup with `show` leaves standard output empty.

### Compatibility

WinGet uses the same JSON property names in every language.

### Performance, Power, and Efficiency

The reporter writes the complete result once. Memory use grows with the number of returned items. Use `--count` on searches to limit results.

## Potential Issues

A search across several sources can succeed with partial results. A caller that discards standard error can miss the warning.

## Future considerations

Additional commands can opt in by defining their result properties and testing the output against representative queries.

## Resources

- [WinGet command reference](../windows/package-manager/winget/index.md)
- [Structured output design discussion](https://github.com/microsoft/winget-cli/pull/6534)
