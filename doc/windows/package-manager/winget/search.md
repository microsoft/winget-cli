---
title: search Command
description: Queries the sources for available applications that can be installed
ms.date: 04/28/2020
ms.topic: overview
ms.localizationpriority: medium
---

# search command (winget)

The **search** command of the [winget](index.md) tool queries the sources for available applications that can be installed.

The **search** command can show all applications available, or it can be filtered down to a specific application. The **search** command is used typically to identify the string to use to install a specific application.

## Usage

`winget search [[-q] <query>] [<options>]`

The following command aliases are available: \
`find`

![Screenshot of the Windows Power Shell window displaying the results of the winget search.](images/search.png)

## Arguments

The following arguments are available.

| Argument  | Description |
 --------------|-------------|
| **-q, --query** |  The query used to search for an app. |

## Show all

If the search command includes no filters or options, it will display all available applications in the default source. You can also search for all applications in another source if you pass in just the **source** option.

## Search strings

Search strings can be filtered with the following options.

| Option  | Description |
 --------------|-------------|
| **--id** | Limits the search to the ID of the application. The ID includes the publisher and the application name. |
| **--name** | Limits the search to the name of the application. |
| **--moniker** | Limits the search to the moniker specified. |
| **--tag** | Limits the search to the tags listed for the application. |
| **--cmd, --command** | Limits the search to the commands listed for the application. |
| **-s, --source** | Find package using the specified source. |
| **-n, --count** | Show no more than specified number of results (between 1 and 1000). |
| **-e, --exact** | Find package using exact match. |
| **--header** | Optional Windows-Package-Manager REST source HTTP header. |
| **--accept-source-agreements** | Accept all source agreements during source operations. |
| **--versions** | Show available versions of the package. |
| **--sort** | Sort package results by a field; repeat to add tie-breakers. |
| **--ascending, --asc** | Sort package results in ascending order. |
| **--descending, --desc** | Sort package results in descending order. |
| **-?, --help** | Gets additional help on this command. |
| **--wait** | Prompts the user to press any key before exiting. |
| **--logs, --open-logs** | Open the default logs location. |
| **--verbose, --verbose-logs** | Enables verbose logging for winget. |
| **--disable-interactivity** | Disable interactive prompts. |

The string will be treated as a substring. The search by default is also case-insensitive. For example, `winget search micro` could return the following:

* Microsoft
* Microscope
* MyMicro

A package's **moniker** is an optional short alias defined in the package manifest, such as `vscode` for Visual Studio Code. Monikers are not guaranteed to be unique. The `--moniker` option limits the search to the moniker field, while a query without field filters searches across the **Id**, **Name**, **Moniker**, **Command**, and **Tag** fields.

```CMD
winget search vscode
winget search --moniker vscode
```

## Search options

The search commands supports a number of options or filters to help limit the results.

| Option  | Description |
 --------------|-------------|
| **-e, --exact** | Uses the exact string in the query, including checking for case-sensitivity. It will not use the default behavior of a substring. |
| **-n, --count** | Restricts the output of the display to the specified count. |
| **-s, --source** | Restricts the search to the specified [source](source.md) name. |

## Search prioritization and result ordering

By default, **winget search** performs a case-insensitive substring match on the query. Results are displayed by relevance, then by name within equal-relevance groups, with or without a query. Relevance compares match quality first, then matched-field importance:

1. **Match quality**: exact, case-insensitive matches are returned before partial matches.
2. **Field priority**: within the same match quality, matches on **Id** are listed first, followed by **Name**, **Moniker**, **Command**, and **Tag**.

The **Match** column in the results shows which field matched the query (for example, `Moniker: vscode`).

The **-e, --exact** option changes the query from a case-insensitive substring match to a case-sensitive exact match. Field filters such as **--id**, **--name**, **--moniker**, **--tag**, and **--command** use the same matching rules, but limit the match to that field. For example:

```CMD
winget search --moniker vscode --exact
```

Name sorting is case-insensitive and uses Windows numeric sorting, so otherwise matching names containing `9.0` precede `10.0`.

Use `--sort` repeatedly to select fields in priority order, for example `winget search Runtime --sort relevance --sort name --descending`. Sort fields override `output.sortOrder`; `--ascending` / `--descending` override `output.sortDirection`. These [settings](list.md#sort-via-user-settings) override the presentation defaults when the corresponding arguments are absent. For example, `["relevance"]` retains incoming order within relevance groups, while `["name"]` makes name the primary key. Fields without a corresponding column do not distinguish rows.

Result limits are applied before presentation sorting. This changes neither repository/API result ordering nor the version ordering shown by `--versions`. Multiple-match candidate tables, including interactive package selection, use the same presentation policy.

By default, the **search** command queries all configured sources except those marked `Explicit`. Use **-s, --source** to select a specific source, including an `Explicit` source. Ordinary search result lists aren't filtered by [source priority](source.md#source-priority); however, **search --versions** resolves a single package and therefore applies source priority like **install** and **show**. To learn how **install** and **show** resolve a query to a single package using monikers and source priority, see [install](install.md#multiple-selections) and [show](show.md#multiple-selections).

## Related topics

* [Use the winget tool to install and manage applications](index.md)
