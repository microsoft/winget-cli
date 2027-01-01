---
author: Zeldris <zeldrisho>, OpenAI Codex <openai>
created on: 2027-01-01
last updated: 2027-01-01
issue id: 2899
---

# Tar installers

For [#2899](https://github.com/microsoft/winget-cli/issues/2899)

## Abstract

Add `InstallerType: tar` for installers distributed as plain or gzip-compressed tar archives. Reuse the ZIP nested-installer workflow, but require tar-specific structural validation before extraction.

## Inspiration

Some publishers distribute their Windows binaries or installers as tar archives. WinGet should be able to install these packages without asking publishers to repackage them as ZIP files or asking users to extract them manually.

## Solution Design

### Manifest and authoring

Manifest version `1.31.0` adds `"tar"` to `InstallerType` in the installer and singleton schemas. It does not add `tar.gz` or `tgz` as installer types. `NestedInstallerType` and `NestedInstallerFiles` retain their ZIP meanings: specify exactly one nested file unless the nested type is `portable` or `font`, where multiple files are allowed. WinGet extracts only the outer archive.

```yaml
PackageIdentifier: Example.Tool
PackageVersion: 1.2.3
ManifestType: installer
ManifestVersion: 1.31.0
InstallerType: tar
NestedInstallerType: portable
NestedInstallerFiles:
  - RelativeFilePath: bin/tool.exe
    PortableCommandAlias: example-tool
Installers:
  - Architecture: x64
    InstallerUrl: https://example.com/tool-1.2.3-windows-x64.tar.gz
    InstallerSha256: 0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef
```

WinGet's schema validation accepts the new type and checks the nested metadata. It does not attest to the contents of the archive; that check runs before extraction. `winget-pkgs` validation must use a client and schema that understand the new type. `winget-create` needs to recognize it for authoring, and the REST source reference implementation needs to accept and serve it before those tools can offer the same support. The WinGet client can read `Tar` from REST sources that serve it.

### Shared workflow and tar-specific extraction

WinGet shares download and hash verification, nested metadata and path checks, and nested installer dispatch with ZIP. Portable files and fonts are installed to their final destinations before cleanup. Tar gets a short, newly created extraction directory beside the download. WinGet never reuses an existing directory: extraction removes its partial output on failure, and the install and repair workflows attempt to remove their own extraction directory when they finish, including on error. ZIP extraction and cleanup are unchanged.

`Tar` describes the archive format, not every format that Windows `tar.exe` can read. The initial scope is plain tar and gzip-compressed tar (`.tar`, `.tar.gz`, `.tgz` are customary extensions). Support for other compression methods varies with the Windows version. WinGet checks the content, not the file extension: it checks for a tar header in the input or directly inside gzip, then requires the system `tar.exe` listing to report a supported tar format and the expected compression. It holds the archive open against writes and replacement across validation and extraction.

Pure's ZIP checker is ZIP-specific and does not validate tar. WinGet instead checks the system tar reader's listing before extraction. A failed or unrecognized listing stops the operation. The check accepts ordinary file data and directories, not symbolic links, hard links, named pipes, or device entries. Paths must be relative and use printable ASCII; WinGet rejects paths that can escape the extraction directory or are ambiguous on Windows, such as paths with reserved device names or trailing dots. The listing may contain at most 10,000 entries and 32 GiB of total listed file data. These checks limit what WinGet will extract; they do not establish that an installer is safe to run.

The existing `archiveExtractionMethod: tar` setting is a ZIP extraction backend. That code invokes `tar.exe` to extract, but does not capture a listing. The tar installer path uses the same system executable with a separate runner because it must inspect the listing and diagnostics before extracting. Neither that setting nor `--ignore-local-archive-malware-scan` changes or bypasses the tar validation. There are no new settings, CLI options, or group policies.

### Client and API behavior

| Operation | Tar behavior |
| --- | --- |
| `install`, `upgrade`, and `import` | Use the normal installation flow and run the nested installer only after the archive and nested paths pass validation. |
| `repair` | When repair downloads and runs the original installer, validate and extract the tar first. Repair based on installed package data does not need the archive. |
| `download` | Save the archive without extracting it or running its nested installer. |
| `uninstall`, `export`, `show`, and `validate` | No tar extraction. Uninstall uses installed package information; the other commands retain their normal behavior. |
| Invalid archive, unsupported compression, or missing nested file | Fail without running the nested installer. |

The same checks apply to local manifests, interactive and non-interactive CLI use (including `--no-vt`, `--disable-interactivity`, and `--silent`), COM, PowerShell, and Configuration. Existing prompt and installer-mode behavior is unchanged.

`PackageInstallerType.Tar` is appended to the deployment API enum. PowerShell appends `Tar` to `PSPackageInstallerType` and explicitly maps it to the deployment value. Cmdlets using the type, such as `Install-WinGetPackage` and `Update-WinGetPackage`, need no new parameters or pipeline output types. Appending the values preserves existing enum numbers.

## UI/UX Design

Tar uses the existing archive progress messages. For example, an unsupported compression method that WinGet recognizes produces:

```text
Extracting archive...
This tar archive uses unsupported compression. WinGet supports uncompressed tar and gzip-compressed tar only.
```

Other validation or extraction failures use `Failed to extract the contents of the archive`. After extraction, missing nested files use the existing nested-installer error.

## Capabilities

### Accessibility

Progress and errors use the existing reporter and do not rely on color or an interactive prompt.

### Security

Validation applies regardless of source and cannot be bypassed with the ZIP scan override. It does not replace hash verification and does not scan the nested installer for malware.

### Reliability

Retries get a newly created directory rather than reusing files from a previous extraction. Cleanup is best effort and does not replace the original operation result.

### Compatibility

This is an additive manifest and API change. Older clients are not expected to install a manifest that uses the new type. Existing ZIP behavior is unchanged.

### Performance, Power, and Efficiency

Listing and extraction are separate passes, so compressed data may be read twice. WinGet streams the listing rather than retaining it in memory, and removes the temporary extraction when it is no longer needed.

## Potential Issues

The listing depends on Windows `tar.exe` output. An unrecognized format or diagnostic fails closed; tests should cover supported Windows versions. Some archives that the executable can open, including those with non-ASCII paths or unsupported compression, cannot be used as WinGet installers under this design. Deep paths can still exceed Windows or nested installer path limits.

## Deprecation Path

Not applicable. Tar support does not replace ZIP or any existing installer type or setting.

## Future considerations

Consider additional tar compression formats when supported Windows versions can handle them consistently. Consider sharing process-launch code or extending ZIP cleanup separately, without changing ZIP validation or making tar validation optional.

## Resources

- [ZIP support specification](https://github.com/microsoft/winget-cli/blob/master/doc/specs/%23140%20-%20ZIP%20Support.md)
- [Installer manifest schema](https://github.com/microsoft/winget-cli/blob/master/schemas/JSON/manifests/latest/manifest.installer.latest.json)
- [Tar installer implementation and review discussion](https://github.com/microsoft/winget-cli/pull/6793)
