---
title: source Command
description: Manages the repositories accessed by Windows Package Manager.
ms.date: 04/28/2020
ms.topic: overview
ms.localizationpriority: medium
---

# source command (winget)

> The **source** command is currently for internal use only. Additional sources are not supported at this time.

The **source** command of the [winget](index.md) tool manages the repositories accessed by Windows Package Manager. With the **source** command you can **add**, **remove**, **list**, and **update** the repositories.

A source provides the data for you to discover and install applications. Only add a new source if you trust it as a secure location.

## Usage

`winget source [<command>] [<options>]`

![Source image](images/source.png)

## Arguments

The following arguments are available.

| Argument  | Description |
|--------------|-------------|
| **-?, --help** |  Gets additional help on this command. |

## Sub-commands

Source supports the following sub-commands for manipulating the sources.

| Sub-command  | Description |
|--------------|-------------|
|  **add** |  Adds a new source. |
|  **edit** | Edits an existing source. |
|  **list** | Enumerates the list of enabled sources. |
|  **update** | Updates a source. |
|  **remove** | Removes a source. |
|  **reset** | Resets **winget** back to the initial configuration.  |
|  **export** | Export current sources |

For more details on a specific command, pass it the help argument. [-?]

## Options

The **source** command supports the following options.

| Option  | Description |
|--------------|-------------|
|  **-n, --name** | The name to identify the source by. |
|  **-a, --arg** | The URL or UNC of the source. |
|  **-t, --type** | The type of source. |
| **-p, --priority** | Sets the source priority for **add** or **edit**. Higher values take precedence; new sources default to `0`. |
| **-?, --help** |  Gets additional help on this command. |
| **--wait** | Prompts the user to press any key before exiting. |
| **--logs, --open-logs** | Open the default logs location. |
| **--verbose, --verbose-logs** | Enables verbose logging for winget. |
| **--disable-interactivity** | Disable interactive prompts. |

## add

The **add** sub-command adds a new source. This sub-command requires the **--name** option and the **name** argument.

Usage: `winget source add [-n, --name] <name> [-a] <url> [[-t] <type>]`

Example:  `winget source add --name Contoso https://www.contoso.com/cache`

The **add** sub-command also supports the optional **type** parameter. The **type** parameter communicates to the client what type of repository it is connecting to. The following types are supported.

| Type  | Description |
|--------------|-------------|
| **Microsoft.PreIndexed.Package** | The type of source \<default>. |
| **Microsoft.Rest** | A Microsoft REST API source. |

## Source priority

Source priority is used when a single-package command (**install**, **show**, or **download**) finds matching packages in more than one source. Only matches from the highest priority source or sources are kept. If a single package remains at that priority, it is selected without requiring **--source**; if multiple packages remain, you must refine the query or specify **--source**.

To prefer a source when resolving packages, set its priority from an elevated terminal:

```powershell
winget source edit --name winget --priority 1
```

If multiple matches remain at the highest priority, refine the query or specify `--source`. Ordinary **search** result lists aren't filtered by source priority; use `--source` to limit search results to one source. However, **search --versions** resolves a single package and therefore applies source priority like **install** and **show**. By default, **search** skips sources marked `Explicit` unless they are selected with `--source`. For more information about resolving multiple matches, see [install](install.md#multiple-selections).

## list

the **list** sub-command enumerates the currently enabled sources. This sub-command also provides details on a specific source.

Usage: `winget source list [-n, --name] <name>`

### list all

The **list** sub-command by itself will reveal the complete list of supported sources. For example:

![Source list image](images/source-list.png)

### list source details

In order to get complete details on the source, pass in the name used to identify the source. For example:

![Source list winget image](images/source-list-winget.png)

**Name** displays the name to identify the source by.
**Type** displays the type of repo.
**Arg** displays the URL or path used by the source.
**Data** displays the optional package name used if appropriate.
**Updated** displays the last date and time the source was updated.

## update

The **update** sub-command forces an update to an individual source or for all.

usage: `winget source update [-n, --name] <name>`

### update all

The **update** sub-command by itself will request and update to each repo. For example: `C:\winget update`

### update source

The **update** sub-command combined with the **--name** option can direct and update to an individual source. For example: `C:\winget source update --name winget`

## remove

The **remove** sub-command removes a source. This sub-command requires the **--name** option and **name argument** in order to identify the source.

Usage: `winget source remove [-n, --name] <name>`

For example: `winget source remove --name Contoso`

## reset

The **reset** sub-command resets the client back to its original configuration. The **reset** sub-command removes all sources and sets the source to the default. This sub-command should only be used in rare cases.

Usage: `winget source reset`

## Default repository

Windows Package Manager specifies a default repository. You can identify the repository by using the **list** command. For example: `winget source list`

## Related topics

* [Use the winget tool to install and manage applications](index.md)
