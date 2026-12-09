## Bug Fixes

### Minor Bug Fixes

* Fixed PowerShell CLI-backed commands to consistently use WinGet from the installed package instead of searching the current directory or PATH. `Assert-WinGetPackageManager` and `Repair-WinGetPackageManager` still check PATH and app-execution alias availability.
