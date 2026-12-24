## Bug Fixes

### Minor Bug Fixes

* `winget list` and `winget upgrade` now skip downloading version data when the installed version number falls within the Add/Remove Programs range of the latest version, reducing network requests.
