## New Features

### Get WinGet query results as JSON

Use `--json` or `-j` with `search`, `list`, `show`, `features`, `source list`, or `upgrade` to read results in scripts.
For example, `winget upgrade --json` lists available upgrades without installing them.
The `list` and `upgrade` results identify installation and upgrade sources when known and group available versions by package.
The JSON document includes the command, supplied arguments, results, warnings and any error. Add `--compact` to write it on one line.
If jq is on your `PATH`, WinGet uses it to color JSON in interactive, non-elevated terminals. Set `NO_COLOR=1` to turn off color.
