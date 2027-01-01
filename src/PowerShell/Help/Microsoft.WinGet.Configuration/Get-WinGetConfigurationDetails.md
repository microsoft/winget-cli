---
external help file: Microsoft.WinGet.Configuration.Cmdlets.dll-Help.xml
Module Name: Microsoft.WinGet.Configuration
online version:
schema: 2.0.0
title: Get-WinGetConfigurationDetails
---

# Get-WinGetConfigurationDetails

## SYNOPSIS

Gets resource details for a configuration set.

## SYNTAX

```
Get-WinGetConfigurationDetails [-Set] <PSConfigurationSet> [<CommonParameters>]
```

## DESCRIPTION

Use this command to resolve the resources that the configuration refers to. It returns the set
with the details populated. If the set already has details, the command warns and returns it.

## EXAMPLES

### Example 1: Resolve the resources in a local file

```powershell
$set = Get-WinGetConfiguration -File .\workstation.winget
$set = Get-WinGetConfigurationDetails -Set $set
```

Review the file and its sources before resolving resources.

## PARAMETERS

### -Set

The configuration set returned by Get-WinGetConfiguration.

```yaml
Type: Microsoft.WinGet.Configuration.Engine.PSObjects.PSConfigurationSet
Parameter Sets: (All)
Aliases:

Required: True
Position: 0
Default value: None
Accept pipeline input: True (ByValue, ByPropertyName)
Accept wildcard characters: False
```

### CommonParameters

This cmdlet supports the [common parameters](https://go.microsoft.com/fwlink/?LinkID=113216).

## INPUTS

### Microsoft.WinGet.Configuration.Engine.PSObjects.PSConfigurationSet

## OUTPUTS

### Microsoft.WinGet.Configuration.Engine.PSObjects.PSConfigurationSet

## NOTES

The module exports the alias `gwgcd`.

## RELATED LINKS

[Get-WinGetConfiguration](Get-WinGetConfiguration.md)

[Test-WinGetConfiguration](Test-WinGetConfiguration.md)
