## Bug Fixes

### Machine-scope portable packages on ARM64

On ARM64 systems, machine-scope Arm64 portable packages are now registered in the 64-bit registry view and listed as Arm64. Before, they were listed as X86, and the next `winget upgrade` replaced them with the X86 build. Machine-scope X64 portable packages are still listed as Arm64 on ARM64, but `winget uninstall` now removes them; before, it reported success without removing anything. An Arm64 package installed by an earlier version is still listed as X86 until its uninstall entry is moved to the 64-bit registry view, which happens the next time the package is installed or upgraded as Arm64, for example with `winget upgrade --id <id> --architecture arm64`.
