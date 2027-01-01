---
external help file: Microsoft.WinGet.Configuration.Cmdlets.dll-Help.xml
Module Name: Microsoft.WinGet.Configuration
online version:
schema: 2.0.0
title: Confirm-WinGetConfiguration
---

# Confirm-WinGetConfiguration

## SYNOPSIS

Checks a configuration set for consistency.

## SYNTAX

```
Confirm-WinGetConfiguration [-Set] <PSConfigurationSet> [<CommonParameters>]
```

## DESCRIPTION

Use this check to find conflicts within a configuration. To compare the requested state with the
current machine, use Test-WinGetConfiguration.

## EXAMPLES

### Example 1: Inspect the consistency check result

```powershell
$set = Get-WinGetConfiguration -File .\workstation.winget
$result = Confirm-WinGetConfiguration -Set $set
$result.ResultCode
```

Inspect $result.UnitResults for information about individual units.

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

### Microsoft.WinGet.Configuration.Engine.PSObjects.PSValidateConfigurationSetResult

## NOTES

The module exports the alias `cnwgc`.

## RELATED LINKS

[Get-WinGetConfiguration](Get-WinGetConfiguration.md)

[Test-WinGetConfiguration](Test-WinGetConfiguration.md)
