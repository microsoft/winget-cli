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

$ResourceScript = (Resolve-Path -LiteralPath $ResourceScript).Path
$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory).TrimEnd('\')
if ($OutputDirectory -eq [IO.Path]::GetPathRoot($OutputDirectory + '\').TrimEnd('\') -or
    $ResourceScript.StartsWith($OutputDirectory + '\', [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Compressed resources require a dedicated output directory outside the source resource directory.'
}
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
if ($Clean) {
    foreach ($path in $previousOutputs) {
        if (Test-Path -LiteralPath $path) {
            Remove-Item -LiteralPath $path
        }
    }
    return
}
if (Test-Path -LiteralPath $stamp) {
    Remove-Item -LiteralPath $stamp
}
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

$utf8 = New-Object Text.UTF8Encoding($false, $true)
$outputs = New-Object 'Collections.Generic.List[string]'
$records = New-Object 'Collections.Generic.List[object]'
$script = [IO.File]::ReadAllText($ResourceScript, $utf8)
$script = [regex]::Replace($script, '(?m)^(\s*#include\s+)"([^"\r\n]+)"', [Text.RegularExpressions.MatchEvaluator] {
    param($match)
    $header = Join-Path $sourceDirectory $match.Groups[2].Value
    if (Test-Path -LiteralPath $header -PathType Leaf) {
        return $match.Groups[1].Value + '"' + [IO.Path]::GetFullPath($header).Replace('\', '\\') + '"'
    }
    return $match.Value
})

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

$generated = New-Object Text.StringBuilder
$cursor = 0
foreach ($match in $resourceMatches) {
    [void]$generated.Append($script.Substring($cursor, $match.Index - $cursor))
    $source = [IO.Path]::GetFullPath((Join-Path $sourceDirectory $match.Groups['path'].Value.Replace('\\', '\')))
    if ($source.StartsWith($OutputDirectory + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw "Resource source must not be in the generated output directory: '$source'."
    }
    try {
        $raw = [IO.File]::ReadAllBytes($source)
        $input = $raw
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
        $compressed = [WinGet.Build.CompressedResources]::Pack($input)
    }
    catch {
        throw "Packing resource '$source' failed: $_"
    }

    $payload = Join-Path $OutputDirectory ('resource-{0:D4}.bin' -f $records.Count)
    [WinGet.Build.CompressedResources]::WriteIfChanged($payload, $compressed)
    $outputs.Add($payload)
    $name = $match.Groups['name'].Value
    $type = $match.Groups['type'].Value
    [void]$generated.AppendFormat('{0} {1} "{2}"', $name, $type, $payload.Replace('\', '\\'))
    if ($TestOriginalResources) {
        [void]$generated.AppendLine()
        [void]$generated.AppendFormat('{0} ORIGINAL_{1} "{2}"', $name, $type.Trim('"').ToUpperInvariant(), $source.Replace('\', '\\'))
    }
    $records.Add([pscustomobject]@{
        Name = $name; Type = $type; Source = $source; Payload = $payload
        OriginalBytes = $raw.Length; PreprocessedBytes = $input.Length; CompressedBytes = $compressed.Length
    })
    $cursor = $match.Index + $match.Length
}
[void]$generated.Append($script.Substring($cursor))

$generatedScript = Join-Path $OutputDirectory ([IO.Path]::GetFileName($ResourceScript))
$unicode = [Text.Encoding]::Unicode
[WinGet.Build.CompressedResources]::WriteIfChanged($generatedScript, ($unicode.GetPreamble() + $unicode.GetBytes($generated.ToString())))
$outputs.Add($generatedScript)
$report = Join-Path $OutputDirectory 'resources.json'
$reportJson = [pscustomobject]@{ ResourceScript = $ResourceScript; Preprocess = $Preprocess; Resources = @($records.ToArray()) } | ConvertTo-Json -Depth 4
[WinGet.Build.CompressedResources]::WriteIfChanged($report, $utf8.GetBytes($reportJson))
$outputs.Add($report)
$outputs.Add($outputList)
$outputs.Add($stamp)
[WinGet.Build.CompressedResources]::WriteIfChanged($outputList, $utf8.GetBytes(($outputs.ToArray() -join "`r`n") + "`r`n"))
foreach ($path in $previousOutputs) {
    if (-not $outputs.Contains($path) -and (Test-Path -LiteralPath $path)) {
        Remove-Item -LiteralPath $path
    }
}
[IO.File]::WriteAllText($stamp, '', $utf8)
if ($TouchOutputs) {
    $now = [DateTime]::UtcNow
    foreach ($path in $outputs) {
        [IO.File]::SetLastWriteTimeUtc($path, $now)
    }
}
$before = ($records | Measure-Object OriginalBytes -Sum).Sum
$after = ($records | Measure-Object CompressedBytes -Sum).Sum
Write-Host "Packed $($records.Count) resources from '$ResourceScript': $before -> $after bytes."
