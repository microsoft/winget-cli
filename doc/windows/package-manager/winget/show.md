---
title: show Command
description: Displays details for the specified application, including details on the source of the application as well as the metadata associated with the application.
ms.date: 04/28/2020
ms.topic: overview
ms.localizationpriority: medium
---

# show command (winget)

The **show** command of the [winget](index.md) tool displays details for the specified application, including details on the source of the application as well as the metadata associated with the application.

The **show** command searches for a single application. When matching against **Id**, **Name**, or **Moniker**, the query must match the complete field value, ignoring case by default; use **-e, --exact** to require case-sensitive matching. The query is also checked against **PackageFamilyName** and **ProductCode** identifiers.

The **show** command only shows metadata that was submitted with the application. If the submitted application excludes some metadata, then the data will not be displayed.

## Usage

`winget show [[-q] <query>] [<options>]`

The following command aliases are available: \
`view`

![show command](images/show.png)

## Arguments

The following arguments are available.

| Argument  | Description |
|--------------|-------------|
| **-q, --query** |  The query used to search for an application. |

## Options

The following options are available.

| Option  | Description |
|--------------|-------------|
| **-m,--manifest** | The path to the manifest of the application to install. |
| **--id**         |  Filter results by ID. |
| **--name**   |      Filter results by name. |
| **--moniker**   |  Filter results by application moniker. |
| **-v,--version** |  Use the specified version. The default is the latest version. |
| **-s,--source** |   Find the application using the specified [source](source.md). |
| **-e,--exact**     | Find the application using an exact, case-sensitive match. Without this option, matching is case-insensitive. |
| **--versions**    | Show available versions of the application. |
| **--scope** | Select install scope (user or machine). |
| **-a, --architecture** | Select the architecture. |
| **--installer-type** | Select the installer type. |
| **--locale** | Locale to use (BCP 47 format, such as `en-US` or the language-only tag `en`). |
| **--header** | Optional Windows-Package-Manager REST source HTTP header. |
| **--accept-source-agreements** | Accept all source agreements during source operations. |
| **-?, --help** | Gets additional help on this command. |
| **--wait** | Prompts the user to press any key before exiting. |
| **--logs, --open-logs** | Open the default logs location. |
| **--verbose, --verbose-logs** | Enables verbose logging for winget. |
| **--disable-interactivity** | Disable interactive prompts. |

## Multiple selections

If the query provided to **winget** does not result in a single application, then **winget** will display the results of the search. This will provide you with the additional data necessary to refine the search.

The query is matched against **Id**, **Name**, and **Moniker** (case-insensitive by default, or case-sensitive with **--exact**), as well as **PackageFamilyName** and **ProductCode** identifiers. Commands and tags aren't used to resolve a **show** query. For indexed sources, when several applications match, results are ordered by the field that matched: **Id** matches are listed first, followed by **Name**, then **Moniker**. For a positional query without field filters, results from REST sources aren't assigned field match criteria, so with equal source priorities an indexed **Moniker** match can be listed before a REST **Id** match. When a field filter such as **--id** is used, REST results can receive that field's match criterion.

A moniker is an optional short alias defined in the package manifest (for example, `vscode` for Visual Studio Code). If a moniker is unique, you can use it directly or with **--moniker**:

```CMD
winget show vscode
winget show --moniker vscode
```

If several packages share a moniker, all matching packages are shown so you can refine the query.

If multiple sources provide matching applications, **winget** keeps only the matches from the highest priority [source](source.md#source-priority) (or sources) and ignores lower-priority matches. This can resolve an ambiguous query. If multiple matches remain, refine the query with **--id**, **--name**, **--moniker**, **--exact**, or **--source**.

When the experimental `interactivePackageSelection` feature is enabled (see [settings](settings.md)), **winget** displays a numbered list of matching applications so you can select one. Interactive selection is skipped when interactivity is disabled (for example, with **--disable-interactivity**) or when input or output is redirected; in those cases, **winget** displays the ambiguity error as usual. See [install](install.md#multiple-selections) for more examples.

## Results of show

If a single application is detected, the following data will be displayed.

### Metadata

| Value  | Description |
|--------------|-------------|
| **Version** | Version of the application. |
| **Publisher** | Publisher of the application. |
| **Moniker** | Moniker of the application, if provided in the manifest. |
| **Description** | Description of the application. |
| **Homepage**  | Homepage of the application. |
| **License**  | License of the application. |
| **LicenseUrl** | The URL to the license file of the application. |

### Installer details

| Value  | Description |
|--------------|-------------|
| **Type**  | The type of installer. |
| **Download Url** | The Url of the installer. |
| **SHA256** | The Sha-256 of the installer.  |

## Related topics

* [Use the winget tool to install and manage applications](index.md)
