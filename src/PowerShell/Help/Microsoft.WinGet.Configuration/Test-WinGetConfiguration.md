---
external help file: Microsoft.WinGet.Configuration.Cmdlets.dll-Help.xml
Module Name: Microsoft.WinGet.Configuration
online version:
schema: 2.0.0
title: Test-WinGetConfiguration
---

# Test-WinGetConfiguration

## SYNOPSIS

Tests whether this machine matches a configuration.

## SYNTAX

```
Test-WinGetConfiguration [-Set] <PSConfigurationSet>
 [-AcceptConfigurationAgreements] [<CommonParameters>]
```

## DESCRIPTION

The command runs the resource tests and reports the current state. Review the resources before
you accept the prompt. Testing can involve downloading modules and running resource code.

## EXAMPLES

### Example 1: Check the workstation before applying changes

```powershell
$set = Get-WinGetConfiguration -File .\workstation.winget
$result = Test-WinGetConfiguration -Set $set
$result.TestResult
```

Use $result.UnitResults to inspect the individual resource tests.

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

### Microsoft.WinGet.Configuration.Engine.PSObjects.PSTestConfigurationSetResult

## NOTES

The module exports the alias `twgc`.

## RELATED LINKS

[Confirm-WinGetConfiguration](Confirm-WinGetConfiguration.md)

[Invoke-WinGetConfiguration](Invoke-WinGetConfiguration.md)
