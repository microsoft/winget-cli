---
external help file: Microsoft.WinGet.Configuration.Cmdlets.dll-Help.xml
Module Name: Microsoft.WinGet.Configuration
online version:
schema: 2.0.0
title: Remove-WinGetConfigurationHistory
---

# Remove-WinGetConfigurationHistory

## SYNOPSIS

Removes one configuration set from history.

## SYNTAX

```
Remove-WinGetConfigurationHistory [-Set] <PSConfigurationSet> [<CommonParameters>]
```

## DESCRIPTION

This removes the history entry. It does not uninstall software or revert settings from the
original run.

## EXAMPLES

### Example 1: Remove a selected history entry

```powershell
(Get-WinGetConfiguration -All) | Select-Object Name, InstanceIdentifier
$id = Read-Host "Instance identifier to remove"
$entry = Get-WinGetConfiguration -InstanceIdentifier $id
if ($entry) { Remove-WinGetConfigurationHistory -Set $entry }
```

Check the name and identifier before entering the ID. The last command deletes that entry.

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

### None

## NOTES

The module exports the alias `rwgch`.

## RELATED LINKS

[Get-WinGetConfiguration](Get-WinGetConfiguration.md)

[ConvertTo-WinGetConfigurationYaml](ConvertTo-WinGetConfigurationYaml.md)
