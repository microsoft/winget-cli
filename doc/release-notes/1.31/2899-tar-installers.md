## New Features

### Tar installers

* Manifest version 1.31 supports `InstallerType: tar` for uncompressed (`.tar`) and gzip-compressed (`.tar.gz` or `.tgz`) tar archives, with `NestedInstallerType` and `NestedInstallerFiles` as for ZIP. File extensions are not installer-type aliases. Other compression formats are not supported because they are not available across all supported versions of Windows.
* WinGet requires a valid tar listing before extracting, including for local manifests. It accepts regular files and directories with unambiguous relative Windows paths using printable ASCII characters only and rejects links, special files, more than 10,000 entries, or more than 32 GiB of listed content. This is structural validation, not a malware scan.
