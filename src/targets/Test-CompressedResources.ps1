# Copyright (c) Microsoft Corporation.
# Licensed under the MIT License.
[CmdletBinding()]
param(
    [string] $ResourceCompiler,
    [string] $MSBuild
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Assert-True {
    param([bool] $Condition, [string] $Message)
    if (-not $Condition) { throw $Message }
}

function Assert-Failure {
    param([scriptblock] $Action, [string] $Message)
    try { & $Action }
    catch {
        Assert-True ($_.Exception.Message.Contains($Message)) "Unexpected error: $_"
        return
    }
    throw "Expected failure containing '$Message'."
}

function Read-Report {
    param([string] $Directory)
    return ConvertFrom-Json -InputObject ([IO.File]::ReadAllText((Join-Path $Directory 'resources.json')))
}

function Assert-BytesEqual {
    param([byte[]] $Expected, [byte[]] $Actual)
    Assert-True ([Convert]::ToBase64String($Expected) -ceq [Convert]::ToBase64String($Actual)) 'Byte content differs.'
}

function Read-ResourceIdentifier {
    param([IO.BinaryReader] $Reader)
    $character = $Reader.ReadUInt16()
    if ($character -eq 0xFFFF) { return '#' + $Reader.ReadUInt16() }
    $identifier = New-Object Text.StringBuilder
    while ($character -ne 0) {
        [void]$identifier.Append([char]$character)
        $character = $Reader.ReadUInt16()
    }
    return $identifier.ToString()
}

function Assert-CompiledResourceIdentifier {
    param([string] $Script, [string[]] $Expected)
    $compiled = [IO.Path]::ChangeExtension($Script, '.res')
    & $ResourceCompiler /nologo /fo $compiled $Script
    Assert-True ($LASTEXITCODE -eq 0) "Resource compilation failed: $Script"
    $reader = New-Object IO.BinaryReader([IO.File]::OpenRead($compiled))
    try {
        $identifiers = @()
        while ($reader.BaseStream.Position -lt $reader.BaseStream.Length) {
            $start = $reader.BaseStream.Position
            $dataSize = $reader.ReadUInt32()
            $headerSize = $reader.ReadUInt32()
            $type = Read-ResourceIdentifier $reader
            $name = Read-ResourceIdentifier $reader
            if ($dataSize -ne 0) { $identifiers += "$type/$name" }
            $reader.BaseStream.Position = ($start + $headerSize + $dataSize + 3) -band -4L
        }
        Assert-True ($identifiers.Count -eq $Expected.Count) 'Unexpected compiled resource count.'
        foreach ($identifier in $Expected) {
            Assert-True ($identifiers -ccontains $identifier) "Missing compiled resource identifier: $identifier"
        }
    }
    finally {
        $reader.Dispose()
    }
}

$generator = Join-Path $PSScriptRoot 'Generate-CompressedResources.ps1'
$root = Join-Path ([IO.Path]::GetTempPath()) ('WinGet resource tests ' + [Guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($root)
$utf8 = New-Object Text.UTF8Encoding($false, $true)
try {
    if ($MSBuild) {
        $trackingDirectory = Join-Path $root 'tracking'
        [void][IO.Directory]::CreateDirectory($trackingDirectory)
        $trackingProject = Join-Path $root 'tracking.proj'
        $targets = [Security.SecurityElement]::Escape((Join-Path $PSScriptRoot 'CompressedResources.targets'))
        $project = @'
<Project xmlns="http://schemas.microsoft.com/developer/msbuild/2003">
  <PropertyGroup>
    <IntDir>obj\</IntDir>
    <TLogLocation>$(MSBuildProjectDirectory)\tracking\</TLogLocation>
  </PropertyGroup>
  <ItemGroup Condition="'$(DisableCompression)' != 'true'">
    <CustomBuild Include="original resources.rc">
      <CompressionPreprocess>Json</CompressionPreprocess>
    </CustomBuild>
  </ItemGroup>
  <Import Project="{0}" />
  <Target Name="CustomBuild" />
  <Target Name="PrepareForBuild" />
  <Target Name="ResourceCompile" />
</Project>
'@
        [IO.File]::WriteAllText($trackingProject, $project.Replace('{0}', $targets), $utf8)
        $originalRoot = '^' + (Join-Path $root 'original resources.rc').ToUpperInvariant()
        $generatedRoot = '^' + (Join-Path $root 'obj\CompressedResources\tracking\original resources\original resources.rc').ToUpperInvariant()
        $logNames = @('rc.read.1.tlog', 'rc.write.1.tlog', 'rc.command.1.tlog')
        $unrelatedLog = Join-Path $trackingDirectory 'CL.read.1.tlog'
        [IO.File]::WriteAllText($unrelatedLog, $originalRoot, [Text.Encoding]::Unicode)
        foreach ($scenario in @('Clean', 'Current', 'Obsolete', 'AfterReset', 'DirectCompile', 'DesignTime', 'Disabled')) {
            $obsolete = $scenario -in @('Obsolete', 'DirectCompile', 'DesignTime', 'Disabled')
            $expectedLogs = @{}
            foreach ($name in $logNames) {
                if ($scenario -eq 'Clean') { continue }
                $lines = @($generatedRoot, $originalRoot.Substring(1), 'C:\missing toolset\sal.h')
                if ($obsolete -and $name -eq 'rc.read.1.tlog') { $lines += $originalRoot }
                $path = Join-Path $trackingDirectory $name
                [IO.File]::WriteAllLines($path, $lines, [Text.Encoding]::Unicode)
                $expectedLogs[$name] = [IO.File]::ReadAllBytes($path)
            }
            $properties = @()
            if ($scenario -eq 'DesignTime') { $properties += '/p:DesignTimeBuild=true' }
            if ($scenario -eq 'Disabled') { $properties += '/p:DisableCompression=true' }
            $target = if ($scenario -eq 'DirectCompile') { 'ResourceCompile' } else { 'PrepareForBuild' }
            & $MSBuild $trackingProject /nologo /verbosity:minimal "/target:$target" @properties
            Assert-True ($LASTEXITCODE -eq 0) "Tracking fixture failed: $scenario"
            foreach ($name in $logNames) {
                $path = Join-Path $trackingDirectory $name
                if ($scenario -in @('Clean', 'Obsolete', 'DirectCompile')) {
                    Assert-True (-not (Test-Path -LiteralPath $path)) "Unexpected RC tracking remains: $scenario/$name"
                }
                else {
                    Assert-True (Test-Path -LiteralPath $path) "Current RC tracking was deleted: $scenario/$name"
                    Assert-BytesEqual $expectedLogs[$name] ([IO.File]::ReadAllBytes($path))
                }
            }
            Assert-True ([IO.File]::ReadAllText($unrelatedLog) -ceq $originalRoot) 'Unrelated compiler tracking changed.'
        }
        Write-Host 'RC tracking reset tests passed.'
    }

    $script = Join-Path $root 'input resources.rc'
    $source = Join-Path $root 'input schema.json'
    $output = Join-Path $root 'generated resources'
    [IO.File]::WriteAllText($script, '101 901 "input schema.json"', $utf8)
    $json = @'
{
  "text": "spaces stay here",
  "escaped": "quote: \" backslash: \\",
  "pattern": "^[a-z ]+\\s*$",
  "unicode": "\u00e9",
  "numbers": [1.00, -0, 1e+02, 9007199254740993],
  "nested": { "nullable": null, "boolean": true }
}
'@
    $expected = '{"text":"spaces stay here","escaped":"quote: \" backslash: \\","pattern":"^[a-z ]+\\s*$","unicode":"\u00e9","numbers":[1.00,-0,1e+02,9007199254740993],"nested":{"nullable":null,"boolean":true}}'
    $json = $json.Replace('\u00e9', [string][char]0x00E9)
    $expected = $expected.Replace('\u00e9', [string][char]0x00E9)
    [IO.File]::WriteAllBytes($source, ([byte[]](0xEF, 0xBB, 0xBF) + $utf8.GetBytes($json)))
    $originalLibraryPath = $env:LIB
    $testLibraryPath = (Join-Path $root 'missing native libraries') + ';' + $root
    try {
        $env:LIB = $testLibraryPath
        & $generator -ResourceScript $script -OutputDirectory $output -Preprocess Json -TestOriginalResources
        Assert-True ($env:LIB -ceq $testLibraryPath) 'Generator changed the inherited native library path.'
    }
    finally {
        $env:LIB = $originalLibraryPath
    }
    $report = Read-Report $output
    Assert-True ($report.Resources.Count -eq 1) 'Expected one packed JSON resource.'
    $payload = $report.Resources[0].Payload
    $bytes = [IO.File]::ReadAllBytes($payload)
    Assert-BytesEqual $utf8.GetBytes($expected) ([WinGet.Build.CompressedResources]::Unpack($bytes))
    $generatedScript = Join-Path $output 'input resources.rc'
    Assert-True ([IO.File]::ReadAllText($generatedScript).Contains('101 ORIGINAL_901 ')) 'Missing original test resource.'
    if ($ResourceCompiler) {
        Assert-CompiledResourceIdentifier $generatedScript @('#901/#101', 'ORIGINAL_901/#101')
    }

    $timestamp = [DateTime]::new(2001, 1, 1, 0, 0, 0, [DateTimeKind]::Utc)
    [IO.File]::SetLastWriteTimeUtc($payload, $timestamp)
    [IO.File]::SetLastWriteTimeUtc($generatedScript, $timestamp)
    & $generator -ResourceScript $script -OutputDirectory $output -Preprocess Json -TestOriginalResources
    Assert-BytesEqual $bytes ([IO.File]::ReadAllBytes($payload))
    Assert-True ([IO.File]::GetLastWriteTimeUtc($payload) -eq $timestamp) 'Unchanged payload was rewritten.'
    Assert-True ([IO.File]::GetLastWriteTimeUtc($generatedScript) -eq $timestamp) 'Unchanged resource script was rewritten.'
    & $generator -ResourceScript $script -OutputDirectory ($output + '\') -Preprocess Json -TestOriginalResources
    Assert-Failure { & $generator -ResourceScript $script -OutputDirectory $root -Preprocess Json } 'dedicated output directory'
    & $generator -ResourceScript $script -OutputDirectory $output -Preprocess Json -TestOriginalResources -TouchOutputs
    foreach ($path in [IO.File]::ReadAllLines((Join-Path $output 'outputs.list'))) {
        Assert-True ([IO.File]::GetLastWriteTimeUtc($path) -gt $timestamp) 'Build output timestamp was not refreshed.'
    }

    Remove-Item -LiteralPath $payload
    & $generator -ResourceScript $script -OutputDirectory $output -Preprocess Json
    Assert-BytesEqual $bytes ([IO.File]::ReadAllBytes($payload))
    Assert-True (-not [IO.File]::ReadAllText($generatedScript).Contains('ORIGINAL_901')) 'Test-only originals leaked into production output.'

    foreach ($invalid in @('{ "bad": }', '{ "string": "unterminated }', '/* comment */ {}', '{ "number": 1 2 }', '')) {
        [IO.File]::WriteAllText($source, $invalid, $utf8)
        Assert-Failure { & $generator -ResourceScript $script -OutputDirectory $output -Preprocess Json } 'Packing resource'
        Assert-True (-not (Test-Path -LiteralPath (Join-Path $output 'resources.stamp'))) 'Failed generation retained a success stamp.'
    }
    [IO.File]::WriteAllBytes($source, [byte[]](0xFF, 0xFE, 0xFF))
    Assert-Failure { & $generator -ResourceScript $script -OutputDirectory $output -Preprocess Json } 'Packing resource'
    [IO.File]::WriteAllText($source, '{ "updated": true }', $utf8)
    & $generator -ResourceScript $script -OutputDirectory $output -Preprocess Json
    Assert-BytesEqual $utf8.GetBytes('{"updated":true}') ([WinGet.Build.CompressedResources]::Unpack([IO.File]::ReadAllBytes($payload)))

    $binary = Join-Path $root 'binary data.bin'
    $binaryBytes = [byte[]](0, 255, 0, 1, 0, 2, 128, 13, 10)
    [IO.File]::WriteAllBytes($binary, $binaryBytes)
    [IO.File]::WriteAllText($script, '101 901 "input schema.json"' + "`r`n" + '"named" "BinaryTest" "binary data.bin"', $utf8)
    & $generator -ResourceScript $script -OutputDirectory $output
    $report = Read-Report $output
    $binaryPayload = $report.Resources[1].Payload
    $binaryPacked = [IO.File]::ReadAllBytes($binaryPayload)
    Assert-BytesEqual $binaryBytes ([WinGet.Build.CompressedResources]::Unpack($binaryPacked))
    Assert-Failure { [WinGet.Build.CompressedResources]::Unpack([byte[]](0, 0, 0)) } 'decompressed resource size'
    Assert-Failure { [WinGet.Build.CompressedResources]::Unpack([byte[]]$binaryPacked[0..($binaryPacked.Length - 2)]) } ''
    Assert-Failure { [WinGet.Build.CompressedResources]::Pack([byte[]]@()) } 'must not be empty'

    [IO.File]::WriteAllText($script, '101 901 "input schema.json"', $utf8)
    & $generator -ResourceScript $script -OutputDirectory $output -Preprocess Json
    Assert-True (-not (Test-Path -LiteralPath $binaryPayload)) 'Removed resource left a stale payload.'
    [IO.File]::WriteAllText($script, '101 901 "missing.json"', $utf8)
    Assert-Failure { & $generator -ResourceScript $script -OutputDirectory $output -Preprocess Json } 'Packing resource'

    foreach ($newline in @("`n", "`r`n")) {
        $inline = @('102 901 BEGIN', '    0x0000, 0x0000', 'END') -join $newline
        [IO.File]::WriteAllText($script, ('101 901 "binary data.bin"' + $newline + $inline + $newline), $utf8)
        & $generator -ResourceScript $script -OutputDirectory $output
        $report = Read-Report $output
        Assert-True ($report.Resources.Count -eq 1) 'Expected one file-backed resource beside inline data.'
        Assert-BytesEqual $binaryBytes ([WinGet.Build.CompressedResources]::Unpack([IO.File]::ReadAllBytes($report.Resources[0].Payload)))
        Assert-True ([IO.File]::ReadAllText($generatedScript).Contains($inline)) 'Inline resource content changed.'
        if ($ResourceCompiler) {
            Assert-CompiledResourceIdentifier $generatedScript @('#901/#101', '#901/#102')
        }

        [IO.File]::WriteAllText($script, ('101 901 "input schema.json"' + $newline + $inline + $newline), $utf8)
        Assert-Failure { & $generator -ResourceScript $script -OutputDirectory $output -Preprocess Json } 'Unsupported resource declaration'
        [IO.File]::WriteAllText($script, ('101 901 "input schema.json"' + $newline + '102 901 UNSUPPORTED_PATH_MACRO' + $newline), $utf8)
        Assert-Failure { & $generator -ResourceScript $script -OutputDirectory $output -Preprocess Json } 'Unsupported resource declaration'
    }

    [IO.File]::WriteAllText($script, '101 901 "input schema.json"', $utf8)
    $processes = @()
    try {
        foreach ($index in 1..2) {
            $start = New-Object Diagnostics.ProcessStartInfo
            $start.FileName = 'powershell.exe'
            $start.Arguments = '-NoProfile -ExecutionPolicy Bypass -File "{0}" -ResourceScript "{1}" -OutputDirectory "{2}" -Preprocess Json' -f $generator, $script, (Join-Path $root "parallel $index")
            $start.UseShellExecute = $false
            $processes += [Diagnostics.Process]::Start($start)
        }
        foreach ($process in $processes) {
            $process.WaitForExit()
            Assert-True ($process.ExitCode -eq 0) 'Parallel resource generation failed.'
        }
    }
    finally {
        foreach ($process in $processes) {
            if (-not $process.HasExited) { $process.Kill(); $process.WaitForExit() }
            $process.Dispose()
        }
    }

    $repo = Split-Path (Split-Path $PSScriptRoot)
    if ($ResourceCompiler) {
        $testResources = Join-Path $repo 'src\AppInstallerCLITests\CompressedResources.rc'
        $testOutput = Join-Path $root 'native test resources'
        & $generator -ResourceScript $testResources -OutputDirectory $testOutput -TestOriginalResources
        Assert-CompiledResourceIdentifier (Join-Path $testOutput 'CompressedResources.rc') @(
            'COMPRESSED_RESOURCE_TEST/BINARY', 'ORIGINAL_COMPRESSED_RESOURCE_TEST/BINARY',
            'COMPRESSED_RESOURCE_TEST/INVALID_JSON', 'ORIGINAL_COMPRESSED_RESOURCE_TEST/INVALID_JSON',
            'COMPRESSED_RESOURCE_TEST/CORRUPT'
        )
        Write-Host 'Compiled resource identifier tests passed.'
    }
    else {
        Write-Host 'Compiled resource identifier tests not run; pass -ResourceCompiler with the Windows SDK rc.exe path.'
    }
    $count = 0
    foreach ($collection in @('ManifestSchema', 'WinGetSchemas')) {
        $canonical = Join-Path $repo "src\$collection\$collection.rc"
        $corpusOutput = Join-Path $root $collection
        & $generator -ResourceScript $canonical -OutputDirectory $corpusOutput -Preprocess Json
        $corpus = Read-Report $corpusOutput
        foreach ($resource in $corpus.Resources) {
            $sourceJson = [IO.File]::ReadAllText($resource.Source)
            $decoded = $utf8.GetString([WinGet.Build.CompressedResources]::Unpack([IO.File]::ReadAllBytes($resource.Payload)))
            $expectedJson = ConvertTo-Json -InputObject (ConvertFrom-Json -InputObject $sourceJson) -Depth 100 -Compress
            $actualJson = ConvertTo-Json -InputObject (ConvertFrom-Json -InputObject $decoded) -Depth 100 -Compress
            Assert-True ($expectedJson -ceq $actualJson) "Schema semantics changed: $($resource.Source)"
            $count++
        }
        $generatedOutputs = [IO.File]::ReadAllLines((Join-Path $corpusOutput 'outputs.list'))
        & $generator -ResourceScript $canonical -OutputDirectory $corpusOutput -Clean
        foreach ($path in $generatedOutputs) {
            Assert-True (-not (Test-Path -LiteralPath $path)) "Clean left a generated file: $path"
        }
    }
    Write-Host "Compressed resource tests passed, including $count embedded schemas."
}
finally {
    Remove-Item -LiteralPath $root -Recurse -Force
}
