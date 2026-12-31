---
author: Kaj Kowalski @kjanat
created on: 2026-12-28
last updated: 2026-12-31
issue id: 184
---

# JSON output for WinGet queries

For [#184](https://github.com/microsoft/winget-cli/issues/184)

## Abstract

Use `-j` or `--json` to get one JSON document on standard output, including any warnings or error. Add `--compact` for single-line output. The default uses two-space indentation.

## Inspiration

Scripts that read console tables can lose package identifiers when the terminal is narrow. Column headings also vary with the display language. A JSON option lets callers use the executable directly from any shell.

## Solution Design

Use the existing command parser, query workflows, and JSON channel in the reporter. Build the result from package data before applying table formatting. Keep the existing filters, sorting, version selection and exit codes.

The [1.31 schema](../../schemas/JSON/cli-output/1.31/schema.json) defines the document. `command` uses the full command name, such as `source list`. Each key in `arguments` is a supplied option's long name without dashes. Values are arrays of strings in input order. Flags have empty arrays. A positional search term appears under `query`.

| Command | Result field | Contents |
| --- | --- | --- |
| `search` | `result.packages` | Matches with `Id`, `Name`, `Version` and optional `Source`, `MatchField` and `MatchValue`. |
| `list` | `result.packages` | Installed versions and update availability. Use `--details` for installation metadata, including `LocalId` when it differs from `Id`. |
| `upgrade` or `list --upgrade-available` | `result.packages` | Upgrade candidates. A package can have both `RequiresExplicitUpgrade` and `BlockedByPin` set. |
| `show` | `result.package` | Localized details, the effective `PackageLocale` and the selected installer, including its declared scope when known. `Installer` is null if no installer applies. |
| `show --versions` or `search --versions` | `result.versions` | Versions with `Id`, `Version` and an optional `Channel`. |
| `source list` | `result.sources` | Sources with their configuration, priority and trust flags. |
| `features` | `result.features` | Experimental features and their enabled state. |

For `list` and `upgrade`, `InstalledSource` names the last recorded installation source when known. Use `UpgradeId`, `UpgradeSource`, `AvailableVersion` and the optional `UpgradeChannel` to identify the selected upgrade. Its ID can differ from the installed package's ID. WinGet includes `InstalledArchitecture` when known, using lowercase names such as `x64` and `arm64`.

Each installed item has an `AvailablePackages` array. Each match includes its `Id`, source information when known and a `Versions` array. If the source cannot supply the version history, `Versions` is null and WinGet reports `JsonVersionHistoryUnavailable`. Each version has a `Version` and an optional `Channel`. This list can include versions that the current channel or pin rules exclude from an upgrade.

For each source, `Data` contains the source's extra data as a string when present. `Updated` gives the last update time in UTC. WinGet omits it for sources that have never updated.

WinGet rejects `--json` on upgrade operations that would install packages. Help remains text. JSON queries use silent authentication and reject authentication modes that allow prompts. Users must resolve any required source agreements before running a query or explicitly accept them.

For ZIP packages, `Installer.Type` is `zip`. `NestedInstallerType` identifies the installer inside the archive. Each entry in `NestedInstallerFiles` includes a `RelativeFilePath` and, when defined, a `PortableCommandAlias`.

## UI/UX Design

In an interactive console that supports color, WinGet pipes the result through `jq -C -b .` if it finds `jq.exe` on `PATH`. Redirected output stays plain JSON. Set `NO_COLOR=1` or use `--disable-interactivity` to skip jq.

For example, `winget search --name Git -e -n 1 -s winget -j` returns one package even when several packages match the name.

```json
{
  "$schema": "urn:winget:cli-output:1.31",
  "schemaVersion": "1.31",
  "command": "search",
  "arguments": {
    "count": ["1"],
    "exact": [],
    "json": [],
    "name": ["Git"],
    "source": ["winget"]
  },
  "result": {
    "packages": [
      {
        "Id": "Git.Git",
        "MatchField": "Name",
        "MatchValue": "Git",
        "Name": "Git",
        "Source": "winget",
        "Version": "2.56.1.2"
      }
    ],
    "truncated": true
  },
  "warnings": [
    { "code": "SearchTruncated", "message": "additional entries truncated due to result limit" }
  ],
  "error": null
}
```

To select installed package IDs in PowerShell, run `(winget list --json | ConvertFrom-Json).result.packages.Id`.

## Capabilities

### Accessibility

Scripts and assistive tools can read named properties without inferring column boundaries.

### Security

WinGet replaces header, proxy, account and local manifest values in `arguments` with `<redacted>`. The command event and summary record the output format and schema version. These new telemetry fields contain no arguments or results. Treat package metadata as untrusted text. WinGet passes JSON to jq on standard input and only searches absolute directories on `PATH`. Elevated sessions skip jq.

### Reliability

On success, `error` is null. On failure it contains a signed 32-bit integer `hresult` and a localized `message`. The process returns the original exit code. A failed `show` lookup has a null `result`. A search with no matches returns an empty array in `result.packages` and a nonzero exit code.

Each warning has a `code`, a localized `message` and an optional `source`. The `--nowarn` flag clears the warnings array. You can still check `result.truncated` to see whether a result limit excluded matches.

### Compatibility

WinGet uses the same JSON property names in every language.

### Performance, Power, and Efficiency

The reporter writes the complete result once. Memory use grows with the number of returned items. Use `--count` on searches to limit results.

## Potential Issues

A search across several sources can succeed with partial results. Check `warnings` for source failures.

## Future considerations

Additional commands can opt in by defining their result properties and testing the output against representative queries.

## Resources

- [WinGet command reference](../windows/package-manager/winget/index.md)
- [Structured output design discussion](https://github.com/microsoft/winget-cli/pull/6534)
