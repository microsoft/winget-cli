---
external help file: Microsoft.WinGet.Configuration.Cmdlets.dll-Help.xml
Module Name: Microsoft.WinGet.Configuration
online version:
schema: 2.0.0
title: Invoke-WinGetConfiguration
---

# Invoke-WinGetConfiguration

## SYNOPSIS

Applies a configuration and waits for the result.

## SYNTAX

```
Invoke-WinGetConfiguration [-Set] <PSConfigurationSet>
 [-AcceptConfigurationAgreements] [<CommonParameters>]
```

## DESCRIPTION

This command can install software and change system settings. Review the file and its resources
before accepting the prompt. To keep working while the set runs, use Start-WinGetConfiguration.

## EXAMPLES

### Example 1: Apply a reviewed workstation configuration

```powershell
$set = Get-WinGetConfiguration -File .\workstation.winget
$result = Invoke-WinGetConfiguration -Set $set
$result.UnitResults
```

Check the individual unit results if only part of the configuration applied.

## PARAMETERS

### -AcceptConfigurationAgreements

Accepts the configuration agreements without prompting. The warning still appears. Use this only
after reviewing the configuration and its resources.

```yaml
Type: System.Management.Automation.SwitchParameter
Parameter Sets: (All)
Aliases:

Required: False
Position: Named
Default value: False
Accept pipeline input: True (ByPropertyName)
Accept wildcard characters: False
```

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

### Microsoft.WinGet.Configuration.Engine.PSObjects.PSApplyConfigurationSetResult

## NOTES

The module exports the alias `iwgc`.

## RELATED LINKS

[Test-WinGetConfiguration](Test-WinGetConfiguration.md)

[Start-WinGetConfiguration](Start-WinGetConfiguration.md)
