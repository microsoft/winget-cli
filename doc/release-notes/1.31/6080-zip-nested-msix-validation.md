## Bug Fixes

### Minor Bug Fixes

* Fixed WinGetUtil installer validation failing for `zip` installers whose `NestedInstallerType` is `msix` or `appx`. The nested package is now extracted and validated against the manifest (https://github.com/microsoft/winget-cli/issues/6080).
