## New Features

### Tar installers

* Manifest version 1.31 supports `InstallerType: tar` for uncompressed (`.tar`) and gzip-compressed (`.tar.gz` or `.tgz`) tar archives, with `NestedInstallerType` and `NestedInstallerFiles` as for ZIP. File extensions are not installer-type aliases. Other compression formats are not supported because they are not available across all supported versions of Windows.
* Before extraction, WinGet checks the archive listing, including for installs from local manifests. It accepts ordinary files and directories with unambiguous relative Windows paths made of printable ASCII characters. It rejects symbolic links, hard links, named pipes, and device entries, as well as archives with more than 10,000 entries or 32 GiB of listed file data. This check validates archive structure; it does not scan the installer for malware and cannot be skipped with `--ignore-local-archive-malware-scan`.
