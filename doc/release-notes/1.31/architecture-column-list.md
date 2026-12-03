## New Features

### Architecture column in `winget list`

Adds an `Architecture` column to the output of `winget list`, showing the installed package's architecture (e.g. `X64`, `ARM64`) when available, or `Unknown` when package metadata does not include architecture information. The architecture is read from installed-package metadata and is never guessed.
