---
external help file: Microsoft.WinGet.Configuration.Cmdlets.dll-Help.xml
Module Name: Microsoft.WinGet.Configuration
online version:
schema: 2.0.0
title: ConvertTo-WinGetConfigurationYaml
---

# ConvertTo-WinGetConfigurationYaml

## SYNOPSIS

Returns a configuration set as YAML text.

## SYNTAX

```
ConvertTo-WinGetConfigurationYaml [-Set] <PSConfigurationSet> [<CommonParameters>]
```

## DESCRIPTION

Serialize a set loaded from a file or configuration history. The output is a string, so you can
inspect it before writing it to disk.

## EXAMPLES

### Example 1: Show the YAML for a set

```powershell
$set = Get-WinGetConfiguration -File .\workstation.winget
$set | ConvertTo-WinGetConfigurationYaml
```

The pipeline passes the set to the converter. No output file is created.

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

### System.String

## NOTES

The module exports the alias `ctwgcy`.

## RELATED LINKS

[Get-WinGetConfiguration](Get-WinGetConfiguration.md)

[Get-WinGetConfigurationDetails](Get-WinGetConfigurationDetails.md)
