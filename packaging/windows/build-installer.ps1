$ErrorActionPreference = 'Stop'
$Root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$Build = Join-Path $Root 'build-windows'
$Stage = Join-Path $Build 'install-root'
# Start with a clean staging tree so a previously bundled paw.exe cannot leak into the installer.
if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }
New-Item -ItemType Directory -Force -Path $Stage | Out-Null
$Iscc = Get-Command 'ISCC.exe' -ErrorAction SilentlyContinue
if (-not $Iscc) {
    $Candidates = @(
        "$env:ProgramFiles(x86)\Inno Setup 6\ISCC.exe",
        "$env:ProgramFiles\Inno Setup 6\ISCC.exe"
    )
    $Found = $Candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $Found) { throw 'Inno Setup 6 compiler (ISCC.exe) was not found.' }
    $Iscc = @{ Source = $Found }
}
# SQLite is built in when the amalgamation is present in third_party\sqlite.
$Sqlite = if (Test-Path "$Root\third_party\sqlite\sqlite3.c") { 'ON' } else { 'OFF' }
if ($Sqlite -eq 'OFF') { Write-Warning 'third_party\sqlite\sqlite3.c not found; building without SQLite.' }
cmake -S $Root -B $Build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$Stage" "-DLUCY_ENABLE_SQLITE=$Sqlite"
if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed.' }
cmake --build $Build --config Release --parallel 2
if ($LASTEXITCODE -ne 0) { throw 'Build failed.' }
ctest --test-dir $Build -C Release --output-on-failure
if ($LASTEXITCODE -ne 0) { throw 'Tests failed; refusing to package an unverified build.' }
cmake --install $Build --config Release --prefix "$Stage"
if ($LASTEXITCODE -ne 0) { throw 'Install staging failed.' }
& $Iscc.Source (Join-Path $PSScriptRoot 'Lucy.iss')
if ($LASTEXITCODE -ne 0) { throw 'Inno Setup compilation failed.' }
Write-Host 'Created dist\windows\Lucy-2.1.0-Setup.exe'
