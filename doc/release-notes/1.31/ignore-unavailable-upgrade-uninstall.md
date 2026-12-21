## New Features

### `--ignore-unavailable` flag for `upgrade` and `uninstall`

Added the `--ignore-unavailable` flag to the `upgrade` and `uninstall` commands. When upgrading or uninstalling multiple packages, this flag allows the operation to continue with the remaining packages instead of failing entirely when one or more packages are not found. Unavailable packages are reported as warnings. This brings the same behavior available with `install --ignore-unavailable` and `import --ignore-unavailable` to multi-package upgrades and uninstalls.
