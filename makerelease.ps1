# Release packaging and the build provenance shared with build.ps1.
# -Architecture packages only the named builds (e.g. x64 when this machine has no x86/arm64 compilers and the
# bin\x86, bin\arm64 folders hold older builds); by default every build present must be current. The variable has
# its own name because build.ps1 and the tests dot-source this file next to their own $architecture variables.
param([switch]$FunctionsOnly,
      [Alias('Architecture')][ValidateSet('x64','x86','arm64')][string[]]$PackageArchitectures = @('x64','x86','arm64'))
$ErrorActionPreference = 'Stop'
$script:PluginRoot = $PSScriptRoot
# The version lives in include/Version.h (also read by the resource file and the About texts).
$script:PluginVersion = [regex]::Match((Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'include\Version.h')), '#define NPPMD_VERSION_STRING "([^"]+)"').Groups[1].Value
if (!$script:PluginVersion) { throw 'Cannot read the version from include/Version.h.' }
Add-Type -AssemblyName System.IO.Compression.FileSystem
Add-Type -AssemblyName System.IO.Compression

function Get-PluginSourceState {
    $scope = @('src','include','res','tools','themes','tests','build.ps1','makerelease.ps1','License.txt','README.md','THIRD_PARTY_NOTICES.md')
    $paths = @(& git -c core.quotepath=false -C $script:PluginRoot ls-files -co --exclude-standard -- @scope)
    if ($LASTEXITCODE -ne 0) { throw 'Cannot enumerate the build inputs.' }
    # A tracked file deleted in the working copy is no input any more (git status marks the tree dirty); any other
    # path that cannot be found (a name the console code page garbled) stops the build instead of leaving the digest.
    $deleted = [Collections.Generic.HashSet[string]]::new([string[]]@(& git -c core.quotepath=false -C $script:PluginRoot ls-files -d -- @scope), [StringComparer]::Ordinal)
    if ($LASTEXITCODE -ne 0) { throw 'Cannot enumerate the build inputs.' }
    $unique = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($path in $paths) {
        if ($deleted.Contains($path)) { continue }
        if (!(Test-Path -LiteralPath (Join-Path $script:PluginRoot $path) -PathType Leaf)) { throw "Cannot read the build input $path." }
        [void]$unique.Add($path.Replace('\','/'))
    }
    $sorted = [string[]]@($unique)
    [Array]::Sort($sorted, [StringComparer]::Ordinal)
    # Each file as git stores it: hash-object applies .gitattributes (text=auto), so a working copy that only
    # switched between CRLF and LF (git stash pop, a checkout) keeps its digest and needs no rebuild. Paths go as
    # arguments, in batches well under the 32767-character command line: piped to stdin, Windows PowerShell may
    # prefix a BOM.
    $hashes = [Collections.Generic.List[string]]::new()
    $batch = [Collections.Generic.List[string]]::new(); $length = 0
    foreach ($path in @($sorted) + @($null)) {
        if ($batch.Count -and ($null -eq $path -or $length + $path.Length + 3 -gt 16000)) {
            $hashes.AddRange([string[]]@(& git -C $script:PluginRoot hash-object -- @batch))
            if ($LASTEXITCODE -ne 0) { throw 'Cannot hash the build inputs.' }
            $batch.Clear(); $length = 0
        }
        if ($null -ne $path) { $batch.Add($path); $length += $path.Length + 3 }
    }
    if ($hashes.Count -ne $sorted.Count) { throw 'Cannot hash the build inputs.' }
    $record = [Text.StringBuilder]::new()
    for ($index = 0; $index -lt $sorted.Count; $index++) {
        [void]$record.Append($sorted[$index]).Append([char]0).Append($hashes[$index]).Append([char]10)
    }
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $digest = [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($record.ToString()))).Replace('-','').ToLowerInvariant() }
    finally { $sha.Dispose() }
    $commit = & git -C $script:PluginRoot rev-parse HEAD
    if ($LASTEXITCODE -ne 0) { throw 'Cannot identify the source commit.' }
    $dirty = @(& git -C $script:PluginRoot status --porcelain --untracked-files=normal -- @scope).Count -gt 0
    [pscustomobject]@{ commit=$commit; treeDigest=$digest; dirty=$dirty }
}

function Get-PluginPeArchitecture([string]$Path) {
    $file = [IO.File]::OpenRead($Path)
    $reader = [IO.BinaryReader]::new($file)
    try {
        if ($file.Length -lt 64 -or $reader.ReadUInt16() -ne 0x5a4d) { throw "Invalid PE file: $Path" }
        $file.Position = 0x3c
        $offset = $reader.ReadInt32()
        if ($offset -lt 64 -or $offset + 6 -gt $file.Length) { throw "Invalid PE header: $Path" }
        $file.Position = $offset
        if ($reader.ReadUInt32() -ne 0x4550) { throw "Invalid PE signature: $Path" }
        switch ($reader.ReadUInt16()) { 0x8664 { 'x64' } 0x14c { 'x86' } 0xaa64 { 'arm64' } default { throw "Unsupported PE architecture: $Path" } }
    } finally { $reader.Dispose(); $file.Dispose() }
}

function Write-PluginBuildInfo([string]$Architecture, [string]$BinaryDirectory) {
    $infoPath = Join-Path $BinaryDirectory 'build-info.json'
    $after = Get-PluginSourceState
    if (!$script:PluginSourceBefore -or $after.commit -ne $script:PluginSourceBefore.commit -or
        $after.treeDigest -ne $script:PluginSourceBefore.treeDigest) { throw 'Sources changed during compilation; no build-info was written.' }
    $files = @()
    foreach ($name in @('NppMarkdownNext.dll','WebView2Loader.dll','README.md','License.txt','THIRD_PARTY_NOTICES.md','themes/BEARDED_LICENSE')) {
        $path = if ($name.EndsWith('.dll')) { Join-Path $BinaryDirectory $name } else { Join-Path $script:PluginRoot $name }
        $file = Get-Item -LiteralPath $path
        if ($name.EndsWith('.dll') -and (Get-PluginPeArchitecture $path) -ne $Architecture) { throw "Wrong $Architecture binary: $name" }
        $files += [pscustomobject]@{path=$name; size=$file.Length; sha256=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()}
    }
    $info = [pscustomobject]@{schemaVersion=1; product='NppMarkdownNext'; version=$script:PluginVersion;
        architecture=$Architecture; source=$after; builtAtUtc=[DateTime]::UtcNow.ToString('o'); files=$files}
    [IO.File]::WriteAllText($infoPath, ($info | ConvertTo-Json -Depth 6), [Text.UTF8Encoding]::new($false))
    $info
}

function Start-PluginBuild([string]$BinaryDirectory) {
    $info = Join-Path $BinaryDirectory 'build-info.json'
    if (Test-Path -LiteralPath $info) { Remove-Item -LiteralPath $info -Force }
    $script:PluginSourceBefore = Get-PluginSourceState
}

function Assert-PluginArchive([string]$ArchivePath) {
    $zip = [IO.Compression.ZipFile]::OpenRead($ArchivePath)
    try {
        $entries = @{}
        foreach ($entry in $zip.Entries) {
            $name = $entry.FullName
            if ($name -ceq 'themes/') { continue }
            if ($name -cnotin @('NppMarkdownNext.dll','WebView2Loader.dll','README.md','License.txt','THIRD_PARTY_NOTICES.md','themes/BEARDED_LICENSE','provenance.json','build-info.json','manifest.json') -or $entries.ContainsKey($name)) { throw "Unsafe or duplicate ZIP entry: $name" }
            $entries[$name] = $entry
        }
        foreach ($name in @('NppMarkdownNext.dll','WebView2Loader.dll','manifest.json')) {
            if (!$entries.ContainsKey($name) -or $entries[$name].FullName -cne $name) { throw "Required root entry is missing: $name" }
        }
        $reader = [IO.StreamReader]::new($entries['manifest.json'].Open())
        try { $manifest = $reader.ReadToEnd() | ConvertFrom-Json } finally { $reader.Dispose() }
        if ($manifest.schemaVersion -ne 1 -or $manifest.product -ne 'NppMarkdownNext' -or
            $manifest.architecture -notin @('x64','x86','arm64') -or !$manifest.version -or
            $manifest.source.commit -notmatch '^[0-9a-f]{40}$' -or $manifest.source.treeDigest -notmatch '^[0-9a-f]{64}$' -or
            $manifest.source.dirty -isnot [bool]) { throw 'Invalid package manifest.' }
        $seen = @{}
        foreach ($file in $manifest.files) {
            $name = [string]$file.path
            if ($name -eq 'manifest.json' -or !$entries.ContainsKey($name) -or $seen.ContainsKey($name) -or
                $entries[$name].FullName -cne $name -or $file.sha256 -notmatch '^[0-9a-f]{64}$') { throw "Invalid manifest file: $name" }
            $seen[$name] = $true
            $stream = $entries[$name].Open(); $sha = [Security.Cryptography.SHA256]::Create()
            try { $hash = [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-','').ToLowerInvariant() }
            finally { $sha.Dispose(); $stream.Dispose() }
            if ($hash -cne $file.sha256 -or $entries[$name].Length -ne $file.size) { throw "Package hash/size mismatch: $name" }
        }
        if (!$seen.ContainsKey('NppMarkdownNext.dll') -or !$seen.ContainsKey('WebView2Loader.dll') -or
            $seen.Count -ne $entries.Count - 1) { throw 'The manifest does not cover all package files.' }
        $manifest
    } finally { $zip.Dispose() }
}

# The build's provenance must name this architecture and the current sources; returns it.
function Assert-PluginBuildCurrent([string]$Architecture, [string]$BinaryDirectory) {
    $infoPath = Join-Path $BinaryDirectory 'build-info.json'
    $info = if (Test-Path -LiteralPath $infoPath -PathType Leaf) { try { Get-Content -LiteralPath $infoPath -Raw | ConvertFrom-Json } catch { $null } }
    $state = Get-PluginSourceState
    if (!$info -or $info.architecture -ne $Architecture -or $info.source.commit -ne $state.commit -or
        $info.source.treeDigest -ne $state.treeDigest) {
        throw "Stale $Architecture build-info; rebuild before packaging, or package only fresh builds with -Architecture."
    }
    $info
}

function New-PluginArchive([string]$Architecture, [string]$BinaryDirectory) {
    $info = Assert-PluginBuildCurrent $Architecture $BinaryDirectory
    $infoPath = Join-Path $BinaryDirectory 'build-info.json'
    $release = Join-Path $script:PluginRoot 'Release'
    New-Item -ItemType Directory -Path $release -Force | Out-Null
    $stage = Join-Path $release ('stage-' + $Architecture + '-' + [Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $stage | Out-Null
    $zipPath = Join-Path $release "NppMarkdownNext-$($info.version)-$Architecture.zip"
    $temporaryZip = Join-Path $release ([Guid]::NewGuid().ToString('N') + '.zip')
    try {
        foreach ($file in $info.files) {
            $name = [string]$file.path
            if ($name -cnotin @('NppMarkdownNext.dll','WebView2Loader.dll','README.md','License.txt','THIRD_PARTY_NOTICES.md','themes/BEARDED_LICENSE','provenance.json','build-info.json')) { throw 'Invalid build-info filename.' }
            $source = if ($name.EndsWith('.dll')) { Join-Path $BinaryDirectory $name } else { Join-Path $script:PluginRoot $name }
            if ((Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash.ToLowerInvariant() -cne $file.sha256 -or
                (Get-Item -LiteralPath $source).Length -ne $file.size) { throw "Build output changed: $name" }
            if ($name.EndsWith('.dll') -and (Get-PluginPeArchitecture $source) -ne $Architecture) { throw 'Wrong package architecture.' }
            $stagedPath = Join-Path $stage $name
            New-Item -ItemType Directory -Path (Split-Path $stagedPath -Parent) -Force | Out-Null
            Copy-Item -LiteralPath $source -Destination $stagedPath
        }
        Copy-Item -LiteralPath $infoPath -Destination (Join-Path $stage 'manifest.json')
        $zip = [IO.Compression.ZipFile]::Open($temporaryZip,[IO.Compression.ZipArchiveMode]::Create)
        try {
            if (@($info.files | Where-Object { $_.path.StartsWith('themes/') }).Count) { $null = $zip.CreateEntry('themes/') }
            foreach ($name in (@($info.files.path) + @('manifest.json'))) {
                $null = [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,(Join-Path $stage $name),$name,[IO.Compression.CompressionLevel]::Optimal)
            }
        } finally { $zip.Dispose() }
        $null = Assert-PluginArchive $temporaryZip
        Move-Item -LiteralPath $temporaryZip -Destination $zipPath -Force
        $zipPath
    } finally {
        $resolved = [IO.Path]::GetFullPath($stage)
        if (!$resolved.StartsWith(([IO.Path]::GetFullPath($release) + [IO.Path]::DirectorySeparatorChar), [StringComparison]::OrdinalIgnoreCase)) { throw 'Unsafe staging cleanup path.' }
        Remove-Item -LiteralPath $resolved -Recurse -Force
        if (Test-Path -LiteralPath $temporaryZip) { Remove-Item -LiteralPath $temporaryZip -Force }
    }
}

if ($FunctionsOnly -or $MyInvocation.InvocationName -eq '.') { return }
# Check every build first, so a stale or missing one stops the release before any archive is written.
$builds = @(foreach ($entry in @(@('x64','bin'),@('x86','bin\x86'),@('arm64','bin\arm64'))) {
    if ($entry[0] -notin $PackageArchitectures) { continue }
    $binaryDirectory = Join-Path $script:PluginRoot $entry[1]
    if (!(Test-Path -LiteralPath (Join-Path $binaryDirectory 'NppMarkdownNext.dll'))) {
        if ($PSBoundParameters.ContainsKey('PackageArchitectures')) { throw "No $($entry[0]) build in $($entry[1]); build it or leave it out of -Architecture." }
        continue
    }
    $null = Assert-PluginBuildCurrent $entry[0] $binaryDirectory
    [pscustomobject]@{ Architecture = $entry[0]; Directory = $binaryDirectory }
})
if (!$builds.Count) { throw 'No plugin binaries were found; no release packages were produced. Run build.ps1 first.' }
foreach ($build in $builds) {
    $archive = New-PluginArchive $build.Architecture $build.Directory
    Write-Host "Created verified package: $archive" -ForegroundColor Green
}
