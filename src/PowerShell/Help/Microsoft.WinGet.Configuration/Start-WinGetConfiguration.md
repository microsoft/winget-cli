---
external help file: Microsoft.WinGet.Configuration.Cmdlets.dll-Help.xml
Module Name: Microsoft.WinGet.Configuration
online version:
schema: 2.0.0
title: Start-WinGetConfiguration
---

# Start-WinGetConfiguration

## SYNOPSIS

Starts applying a configuration and returns a configuration job.

## SYNTAX

```
Start-WinGetConfiguration [-Set] <PSConfigurationSet>
 [-AcceptConfigurationAgreements] [<CommonParameters>]
```

## DESCRIPTION

Use this command when you want to continue working in the same session while the configuration
runs. Review the file first. Changes can begin as soon as you accept the prompt.

## EXAMPLES

### Example 1: Start a job and collect its result

```powershell
$set = Get-WinGetConfiguration -File .\workstation.winget
$job = Start-WinGetConfiguration -Set $set
Complete-WinGetConfiguration -ConfigurationJob $job
```

Keep the job object. Complete-WinGetConfiguration waits for that job to finish.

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

### Microsoft.WinGet.Configuration.Engine.PSObjects.PSConfigurationJob

## NOTES

The module exports the alias `sawgc`.

## RELATED LINKS

[Complete-WinGetConfiguration](Complete-WinGetConfiguration.md)

[Stop-WinGetConfiguration](Stop-WinGetConfiguration.md)
