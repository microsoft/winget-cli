---
external help file: Microsoft.WinGet.Configuration.Cmdlets.dll-Help.xml
Module Name: Microsoft.WinGet.Configuration
online version:
schema: 2.0.0
title: Stop-WinGetConfiguration
---

# Stop-WinGetConfiguration

## SYNOPSIS

Requests cancellation of a running configuration job.

## SYNTAX

```
Stop-WinGetConfiguration [-ConfigurationJob] <PSConfigurationJob> [<CommonParameters>]
```

## DESCRIPTION

Use the job object from Start-WinGetConfiguration. Cancellation does not undo changes that
resources have already made.

## EXAMPLES

### Example 1: Cancel a job that is still running

```powershell
Stop-WinGetConfiguration -ConfigurationJob $job
```

Here $job is the object returned earlier in the session by Start-WinGetConfiguration.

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

### None

## NOTES

The module exports the alias `spwgc`.

## RELATED LINKS

[Start-WinGetConfiguration](Start-WinGetConfiguration.md)

[Complete-WinGetConfiguration](Complete-WinGetConfiguration.md)
