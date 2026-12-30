## New Features

### Get WinGet query results as JSON

Use `--json` or `-j` with `search`, `list`, `show`, `features`, `source list`, or `upgrade` to read results in scripts.
For example, `winget upgrade --json` lists available upgrades without installing them.
WinGet sends warnings and errors to standard error so they stay out of the JSON.
If jq is on your `PATH`, WinGet uses it to color JSON in interactive, non-elevated terminals. Set `NO_COLOR=1` to turn off color.
