---
title: install Command
description: Installs the specified application.
ms.date: 04/28/2020
ms.topic: overview
ms.localizationpriority: medium
---

# install command (winget)

The **install** command of the [winget](index.md) tool installs the specified application. Use the [**search**](search.md) command to identify the application you want to install.

The **install** command searches for a single application to install. When matching against **Id**, **Name**, or **Moniker**, the query must match the complete field value, ignoring case by default; use **-e, --exact** to require case-sensitive matching. The query is also checked against **PackageFamilyName** and **ProductCode** identifiers. If there is any ambiguity, you will be prompted to further filter the **install** command to an exact application.

## Usage

`winget install [[-q] <query>] [<options>]`

The following command aliases are available: \
`add`

![search command](images/install.png)

## Arguments

The following arguments are available.

| Argument | Description |
|-------------|-------------|
| **-q, --query** | The query used to search for an app. |

## Options

The options allow you to customize the install experience to meet your needs.

| Option | Description |
|-------------|-------------|
| **-m, --manifest** | Must be followed by the path to the manifest (YAML) file. You can use the manifest to run the install experience from a [local YAML file](#local-install). |
| **--id** | Limits the install to the ID of the application. |
| **--name** | Limits the search to the name of the application. |
| **--moniker** | Limits the search to the moniker listed for the application. |
| **-v, --version** | Enables you to specify an exact version to install. If not specified, latest will install the highest versioned application. |
| **-s, --source** | Restricts the search to the source name provided. Must be followed by the source name. |
| **--scope** | Select install scope (user or machine) |
| **-e, --exact** | Requires the query to match the complete field value with case sensitivity. Without this option, matching is case-insensitive. |
| **-i, --interactive** | Runs the installer in interactive mode. The default experience shows installer progress. |
| **-h, --silent** | Runs the installer in silent mode. This suppresses all UI. The default experience shows installer progress. |
| **-o, --log** | Directs the logging to a log file. You must provide a path to a file that you have the write rights to. |
| **--override** | A string that will be passed directly to the installer. |
| **-l, --location** | Location to install to (if supported). |
| **--force** | Override the installer hash check. |
| **-a, --architecture** | Select the architecture |
| **--installer-type** | Select the installer type |
| **--locale** | Locale to use (BCP 47 format, such as `en-US` or the language-only tag `en`) |
| **--custom** | Arguments to be passed on to the installer in addition to the defaults |
| **--ignore-security-hash** | Ignore the installer hash check failure |
| **--skip-dependencies** | Skip processing package dependencies and Windows features |
| **--ignore-local-archive-malware-scan** | Ignore the malware scan performed as part of installing an archive-type package from a local manifest |
| **--ignore-unavailable** | Ignore unavailable packages when installing multiple packages; remaining packages continue to install |
| **--dependency-source** | Find package dependencies using the specified source |
| **--accept-package-agreements** | Accept all license agreements for packages |
| **--no-upgrade** | Skip upgrade if an installed version already exists |
| **--header** | Optional Windows-Package-Manager REST source HTTP header |
| **--accept-source-agreements** | Accept all source agreements during source operations |
| **-r, --rename** | The value to rename the executable file (portable) |
| **--uninstall-previous** | Uninstall the previous version of the package during the upgrade |
| **--ignore-interactivity** | Disable interactive prompts |
| **-?, --help** | Get additional help on this command. |
| **--wait** | Prompts the user to press any key before exiting |
| **--logs, --open-logs** | Open the default logs location |
| **--verbose, --verbose-logs** | Enables verbose logging for winget |
| **--disable-interactivity** | Disable interactive prompts |

### Example queries

The following example installs a specific version of an application.

```CMD
winget install powertoys --version 0.15.2
```

The following example installs an application from its **Package Identifier**.

```CMD
winget install --id Microsoft.PowerToys
```

The following example installs an application by version and ID.

```CMD
winget install --id Microsoft.PowerToys --version 0.15.2
```

## Multiple selections

If the query provided to **winget** does not result in a single application, then **winget** will display the results of the search. This will provide you with the additional data necessary to refine the search for a correct install.

The query is matched against **Id**, **Name**, and **Moniker** (case-insensitive by default, or case-sensitive with **--exact**), as well as **PackageFamilyName** and **ProductCode** identifiers. Commands and tags aren't used to resolve an **install** query. For indexed sources, when several applications match, results are ordered by the field that matched: **Id** matches are listed first, followed by **Name**, then **Moniker**. For a positional query without field filters, results from REST sources aren't assigned field match criteria, so with equal source priorities an indexed **Moniker** match can be listed before a REST **Id** match. When a field filter such as **--id** is used, REST results can receive that field's match criterion.

A moniker is an optional short alias defined in the package manifest (for example, `vscode` for Visual Studio Code). You can install the application by using the moniker as a positional query if that query resolves to a single application after source-priority filtering. A positional query can also match another application's **Id** or **Name**, so even a unique moniker can produce multiple matches; use **--moniker** to restrict matching to the moniker field:

```CMD
winget install vscode
winget install --moniker vscode
```

If several packages share a moniker, all matching packages are shown so you can refine the query.

If multiple sources provide matching applications, **winget** keeps only the matches from the highest priority [source](source.md#source-priority) (or sources) and ignores lower-priority matches. This can resolve an ambiguous query. Use `winget source edit --priority` to configure source priority.

The best way to limit the selection to one application is to use the **id** of the application combined with the **exact** query option. For example:

```CMD
winget install --id Git.Git -e
```

If multiple matches remain at the highest priority, refine the query or specify a source:

```CMD
winget install --id Git.Git -e --source winget
```

When the experimental `interactivePackageSelection` feature is enabled (see [settings](settings.md)), **winget** displays a numbered list of matching applications so you can select one. Interactive selection is skipped when interactivity is disabled (for example, with **--disable-interactivity**) or when input or output is redirected; in those cases, **winget** displays the ambiguity error as usual.

## Local install

The **manifest** option enables you to install an application by passing in a YAML file directly to the client. If the manifest is a multi file manifest, the directory containing the files must be used. The **manifest** option has the following usage.

Usage: `winget install --manifest <path>`

| Option  | Description |
|---------|-------------|
| **-m, --manifest** | The path to the manifest of the application to install. |

### Log files

The log files for winget unless redirected, will be located in the following folder:  **\%temp%\\AICLI\\*.log**

## Related topics

* [Use the winget tool to install and manage applications](index.md)
