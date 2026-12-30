## New Features

### Get WinGet query results as JSON

Use `--json` or `-j` with `search`, `list`, `show`, `features`, `source list`, or `upgrade` to read results in scripts.
For example, `winget upgrade --json` lists available upgrades without installing them.
WinGet sends warnings and errors to standard error so they stay out of the JSON.
