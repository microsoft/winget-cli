# Copyright (c) Microsoft Corporation.
# Licensed under the MIT License.
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string] $ResourceScript,
    [Parameter(Mandatory)]
    [string] $OutputDirectory,
    [ValidateSet('None', 'Json')]
    [string] $Preprocess = 'None',
    [switch] $TestOriginalResources,
    [switch] $TouchOutputs,
    [switch] $Clean
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# Normalize paths and keep generated files away from the source script and filesystem roots.
$ResourceScript = (Resolve-Path -LiteralPath $ResourceScript).Path
$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory).TrimEnd('\')
$isRootDirectory = $OutputDirectory -eq [IO.Path]::GetPathRoot($OutputDirectory + '\').TrimEnd('\')
$containsSourceScript = $ResourceScript.StartsWith($OutputDirectory + '\', [StringComparison]::OrdinalIgnoreCase)
if ($isRootDirectory -or $containsSourceScript) {
    throw 'Compressed resources require a dedicated output directory outside the source resource directory.'
}
# Track owned outputs so cleanup and later generations only remove files from this directory.
$sourceDirectory = Split-Path $ResourceScript
[void][IO.Directory]::CreateDirectory($OutputDirectory)
$stamp = Join-Path $OutputDirectory 'resources.stamp'
$outputList = Join-Path $OutputDirectory 'outputs.list'
$previousOutputs = if (Test-Path -LiteralPath $outputList) { [IO.File]::ReadAllLines($outputList) } else { @() }
foreach ($path in $previousOutputs) {
    if ([IO.Path]::GetDirectoryName($path) -ne $OutputDirectory) {
        throw "Invalid generated output path in '$outputList': '$path'."
    }
}
# Clean uses the validated inventory without loading the compression helper or generating files.
if ($Clean) {
    foreach ($path in $previousOutputs) {
        if (Test-Path -LiteralPath $path) {
            Remove-Item -LiteralPath $path
        }
    }
    return
}
# Invalidate the previous success stamp before any work that could fail.
if (Test-Path -LiteralPath $stamp) {
    Remove-Item -LiteralPath $stamp
}
# Load the shared compression/minification helper once per PowerShell process.
if (-not ('WinGet.Build.CompressedResources' -as [type])) {
    $nativeLibraryPath = $env:LIB
    try {
        # Native library paths can cause fatal C# compiler search-path warnings.
        $env:LIB = $null
        Add-Type -Path (Join-Path $PSScriptRoot 'CompressedResources.cs')
    }
    finally {
        $env:LIB = $nativeLibraryPath
    }
}

# Reject invalid UTF-8 input and collect output paths and per-resource size measurements.
$utf8 = New-Object Text.UTF8Encoding($false, $true)
$outputs = New-Object 'Collections.Generic.List[string]'
$records = New-Object 'Collections.Generic.List[object]'
$script = [IO.File]::ReadAllText($ResourceScript, $utf8)
# Make existing local includes absolute because the generated .rc lives in a different directory.
# For example, #include "resource.h" must still resolve beside the original script.
$script = [regex]::Replace($script, '(?m)^(\s*#include\s+)"([^"\r\n]+)"', [Text.RegularExpressions.MatchEvaluator] {
    param($match)
    $header = Join-Path $sourceDirectory $match.Groups[2].Value
    if (Test-Path -LiteralPath $header -PathType Leaf) {
        return $match.Groups[1].Value + '"' + [IO.Path]::GetFullPath($header).Replace('\', '\\') + '"'
    }
    return $match.Value
})

# Collect file-backed resources and reject declarations the rewriter cannot handle.
# Accepted: 101 200 "schema.json" or SCHEMA SCHEMA_TYPE "subdir\\schema.json" // comment
# Rejected: 101 200 SCHEMA_PATH or 101 200 DISCARDABLE "schema.json"
# Inline BEGIN blocks are preserved only when JSON preprocessing is disabled.
# For example: DATA BINARY BEGIN, followed by inline data and END on subsequent lines.
$resourcePattern = '(?m)^(?<indent>[ \t]*)(?<name>"[^"\r\n]+"|\w+)[ \t]+(?<type>"[^"\r\n]+"|\w+)[ \t]+"(?<path>[^"\r\n]+)"[ \t]*(?://[^\r\n]*)?\r?$'
$resourceMatches = [regex]::Matches($script, $resourcePattern)
if (-not $resourceMatches.Count) {
    throw "No file-backed resource declarations found in '$ResourceScript'."
}
foreach ($declaration in [regex]::Matches($script, '(?m)^[ \t]*(?:"[^"\r\n]+"|\w+)[ \t]+(?:"[^"\r\n]+"|\w+)[ \t]+[^\s\r\n][^\r\n]*\r?$')) {
    if (-not [regex]::IsMatch($declaration.Value, $resourcePattern) -and
        -not ($Preprocess -eq 'None' -and $declaration.Value -match '\sBEGIN\s*$')) {
        throw "Unsupported resource declaration in '$ResourceScript': $($declaration.Value.Trim())"
    }
}

# Rewrite only matched declarations; copy intervening headers, comments, and inline data unchanged.
$generated = New-Object Text.StringBuilder
$cursor = 0
foreach ($match in $resourceMatches) {
    [void]$generated.Append($script.Substring($cursor, $match.Index - $cursor))
    # Resolve RC-escaped relative paths and prevent generated payloads from becoming source inputs.
    $source = [IO.Path]::GetFullPath((Join-Path $sourceDirectory $match.Groups['path'].Value.Replace('\\', '\')))
    if ($source.StartsWith($OutputDirectory + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw "Resource source must not be in the generated output directory: '$source'."
    }
    try {
        $raw = [IO.File]::ReadAllBytes($source)
        $input = $raw
        # Validate JSON separately, then remove whitespace without changing number or string representations.
        if ($Preprocess -eq 'Json') {
            $json = $utf8.GetString($raw)
            if ($json.Length -and $json[0] -eq [char]0xFEFF) {
                $json = $json.Substring(1)
            }
            if ([string]::IsNullOrWhiteSpace($json)) {
                throw 'JSON resource must not be empty.'
            }
            $null = ConvertFrom-Json -InputObject $json -ErrorAction Stop
            $input = $utf8.GetBytes([WinGet.Build.CompressedResources]::MinifyJson($json))
        }
        # Compress each payload independently so runtime callers can decode just the requested resource.
        $compressed = [WinGet.Build.CompressedResources]::Pack($input)
    }
    catch {
        # Identify the source file when decoding, validation, or compression fails.
        throw "Packing resource '$source' failed: $_"
    }

    # Preserve unchanged payload timestamps and keep resource names/types while replacing their paths.
    $payload = Join-Path $OutputDirectory ('resource-{0:D4}.bin' -f $records.Count)
    [WinGet.Build.CompressedResources]::WriteIfChanged($payload, $compressed)
    $outputs.Add($payload)
    $name = $match.Groups['name'].Value
    $type = $match.Groups['type'].Value
    [void]$generated.AppendFormat('{0} {1} "{2}"', $name, $type, $payload.Replace('\', '\\'))
    if ($TestOriginalResources) {
        # Tests can compare packed and original bytes; production builds omit these extra resources.
        [void]$generated.AppendLine()
        [void]$generated.AppendFormat('{0} ORIGINAL_{1} "{2}"', $name, $type.Trim('"').ToUpperInvariant(), $source.Replace('\', '\\'))
    }
    # Record the mapping and sizes for diagnostics, then advance past the declaration just replaced.
    $records.Add([pscustomobject]@{
        Name = $name; Type = $type; Source = $source; Payload = $payload
        OriginalBytes = $raw.Length; PreprocessedBytes = $input.Length; CompressedBytes = $compressed.Length
    })
    $cursor = $match.Index + $match.Length
}
# Preserve any remaining script text after the last resource declaration.
[void]$generated.Append($script.Substring($cursor))

# Write the generated RC script as UTF-16 with a BOM for the Windows resource compiler.
$generatedScript = Join-Path $OutputDirectory ([IO.Path]::GetFileName($ResourceScript))
$unicode = [Text.Encoding]::Unicode
[WinGet.Build.CompressedResources]::WriteIfChanged($generatedScript, ($unicode.GetPreamble() + $unicode.GetBytes($generated.ToString())))
$outputs.Add($generatedScript)
# Publish source-to-payload mappings and size measurements without rewriting an unchanged report.
$report = Join-Path $OutputDirectory 'resources.json'
$reportJson = [pscustomobject]@{ ResourceScript = $ResourceScript; Preprocess = $Preprocess; Resources = @($records.ToArray()) } | ConvertTo-Json -Depth 4
[WinGet.Build.CompressedResources]::WriteIfChanged($report, $utf8.GetBytes($reportJson))
$outputs.Add($report)
# Save the new output inventory, including itself and the success stamp, for tracking and cleanup.
$outputs.Add($outputList)
$outputs.Add($stamp)
[WinGet.Build.CompressedResources]::WriteIfChanged($outputList, $utf8.GetBytes(($outputs.ToArray() -join "`r`n") + "`r`n"))
# Remove payloads left behind by declarations that no longer appear in the source script.
foreach ($path in $previousOutputs) {
    if (-not $outputs.Contains($path) -and (Test-Path -LiteralPath $path)) {
        Remove-Item -LiteralPath $path
    }
}
# Mark success only after every output and cleanup operation completes.
[IO.File]::WriteAllText($stamp, '', $utf8)
if ($TouchOutputs) {
    # Native custom-build tracking needs fresh timestamps even when generated bytes did not change.
    $now = [DateTime]::UtcNow
    foreach ($path in $outputs) {
        [IO.File]::SetLastWriteTimeUtc($path, $now)
    }
}
# Report total source and packed sizes for the build log.
$before = ($records | Measure-Object OriginalBytes -Sum).Sum
$after = ($records | Measure-Object CompressedBytes -Sum).Sum
Write-Host "Packed $($records.Count) resources from '$ResourceScript': $before -> $after bytes."
