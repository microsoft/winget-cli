## New Features

### Tar installers

* Manifest version 1.31 supports `InstallerType: tar` for tar archives, including `.tar.gz`, with `NestedInstallerType` and `NestedInstallerFiles` as for ZIP. File extensions are not installer-type aliases.
* WinGet requires a valid tar listing before extracting, including for local manifests. It accepts regular files and directories with unambiguous relative Windows paths and rejects links, special files, more than 10,000 entries, or more than 32 GiB of listed content. This is structural validation, not a malware scan.
