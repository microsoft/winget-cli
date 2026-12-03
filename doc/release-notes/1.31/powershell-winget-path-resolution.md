## Bug Fixes

### Minor Bug Fixes

* Fixed PowerShell CLI-backed commands to consistently use the installed, Store-signed WinGet executable instead of searching the current directory or PATH. `Assert-WinGetPackageManager` and `Repair-WinGetPackageManager` still check PATH and app-execution alias availability.
