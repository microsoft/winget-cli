---
external help file: Microsoft.WinGet.Configuration.Cmdlets.dll-Help.xml
Module Name: Microsoft.WinGet.Configuration
online version:
schema: 2.0.0
title: Complete-WinGetConfiguration
---

# Complete-WinGetConfiguration

## SYNOPSIS

Waits for a configuration job and returns its result.

## SYNTAX

```
Complete-WinGetConfiguration [-ConfigurationJob] <PSConfigurationJob> [<CommonParameters>]
```

## DESCRIPTION

Pass the job returned by Start-WinGetConfiguration. If the job has finished, this command
retrieves its result without applying the configuration again.

## EXAMPLES

### Example 1: Wait for a job in the current session

```powershell
$set = Get-WinGetConfiguration -File .\workstation.winget
$job = Start-WinGetConfiguration -Set $set
$result = Complete-WinGetConfiguration -ConfigurationJob $job
```

Review the file before you run this example. The last command waits for the job to finish.

## PARAMETERS

### -ConfigurationJob

The job returned by Start-WinGetConfiguration in this session.

```yaml
Type: Microsoft.WinGet.Configuration.Engine.PSObjects.PSConfigurationJob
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

### Microsoft.WinGet.Configuration.Engine.PSObjects.PSConfigurationJob

## OUTPUTS

### Microsoft.WinGet.Configuration.Engine.PSObjects.PSApplyConfigurationSetResult

## NOTES

The module exports the alias `cmpwgc`.

## RELATED LINKS

[Start-WinGetConfiguration](Start-WinGetConfiguration.md)

[Stop-WinGetConfiguration](Stop-WinGetConfiguration.md)
