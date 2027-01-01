---
external help file: Microsoft.WinGet.Configuration.Cmdlets.dll-Help.xml
Module Name: Microsoft.WinGet.Configuration
online version:
schema: 2.0.0
title: Get-WinGetConfiguration
---

# Get-WinGetConfiguration

## SYNOPSIS

Opens a configuration file or reads configuration history.

## SYNTAX

### OpenConfigurationSetFromFile (Default)

```
Get-WinGetConfiguration [-File] <String> [[-ModulePath] <String>]
 [-ProcessorPath <String>] [<CommonParameters>]
```

### OpenConfigurationSetFromHistory

```
Get-WinGetConfiguration [-InstanceIdentifier] <String> [[-ModulePath] <String>]
 [-ProcessorPath <String>] [<CommonParameters>]
```

### OpenAllConfigurationSetsFromHistory

```
Get-WinGetConfiguration -All [[-ModulePath] <String>]
 [-ProcessorPath <String>] [<CommonParameters>]
```

## DESCRIPTION

Use a file to inspect a proposed configuration. To look up an earlier run, list the history and
use its instance identifier. Opening a set does not apply it.

## EXAMPLES

### Example 1: Inspect a file

```powershell
$set = Get-WinGetConfiguration -File .\workstation.winget
$set | Select-Object Name, SchemaVersion
```

The output identifies the set and the schema version used in the file.

### Example 2: Find a previous configuration

```powershell
(Get-WinGetConfiguration -All) | Select-Object Name, InstanceIdentifier
$id = Read-Host "Instance identifier"
Get-WinGetConfiguration -InstanceIdentifier $id
```

Use the identifier to distinguish entries with the same name.

## PARAMETERS

### -All

Lists all sets in configuration history.

```yaml
Type: System.Management.Automation.SwitchParameter
Parameter Sets: OpenAllConfigurationSetsFromHistory
Aliases:

Required: True
Position: Named
Default value: False
Accept pipeline input: False
Accept wildcard characters: False
```

### -File

Path to the configuration file to open.

```yaml
Type: System.String
Parameter Sets: OpenConfigurationSetFromFile
Aliases:

Required: True
Position: 0
Default value: None
Accept pipeline input: True (ByPropertyName)
Accept wildcard characters: False
```

### -InstanceIdentifier

Identifier of a set in configuration history. Use -All to find the identifier.

```yaml
Type: System.String
Parameter Sets: OpenConfigurationSetFromHistory
Aliases:

Required: True
Position: 0
Default value: None
Accept pipeline input: True (ByPropertyName)
Accept wildcard characters: False
```

### -ModulePath

Module installation location. Specify Default, CurrentUser, AllUsers or an absolute directory
path. AllUsers requires elevation. If omitted, WinGet uses its own module location.

```yaml
Type: System.String
Parameter Sets: (All)
Aliases:

Required: False
Position: 1
Default value: None
Accept pipeline input: True (ByPropertyName)
Accept wildcard characters: False
```

### -ProcessorPath

Path to the DSC v3 executable. Group policy can restrict use of a custom processor.

```yaml
Type: System.String
Parameter Sets: (All)
Aliases:

Required: False
Position: Named
Default value: None
Accept pipeline input: True (ByPropertyName)
Accept wildcard characters: False
```

### CommonParameters

This cmdlet supports the [common parameters](https://go.microsoft.com/fwlink/?LinkID=113216).

## INPUTS

### System.String

## OUTPUTS

### Microsoft.WinGet.Configuration.Engine.PSObjects.PSConfigurationSet

## NOTES

The module exports the alias `gwgc`.

## RELATED LINKS

[Confirm-WinGetConfiguration](Confirm-WinGetConfiguration.md)

[Test-WinGetConfiguration](Test-WinGetConfiguration.md)
