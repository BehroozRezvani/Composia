param(
    [ValidateSet('debug', 'release', 'coverage', 'asan')]
    [string]$Preset = 'debug',
    [switch]$Test,
    [switch]$TestPort,
    [switch]$Benchmarks,
    [ValidateSet('', 'core', 'desktop')]
    [string]$TestLabel = ''
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot -Parent
Push-Location $repoRoot
try {
    $installer = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer'
    $vswhere = Join-Path $installer 'vswhere.exe'
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vsPath) { throw 'Install Visual Studio C++ desktop build tools and a Windows 10/11 SDK.' }
    $env:PATH = "$installer;$env:PATH"
    Import-Module (Join-Path $vsPath 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
    Enter-VsDevShell -VsInstallPath $vsPath -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64'
    # Prefer the clang-cl shipped with this STL. The standalone LLVM on PATH can be older
    # than the minimum compiler supported by the installed Visual Studio toolset.
    $bundledLlvm = Join-Path $vsPath 'VC/Tools/Llvm/x64/bin'
    if (Test-Path "$bundledLlvm/clang-cl.exe") { $env:PATH = "$bundledLlvm;$env:PATH" }
    $env:VCPKG_ROOT = Join-Path $repoRoot 'external\vcpkg'
    if (!(Test-Path 'external/vcpkg/bootstrap-vcpkg.bat')) {
        & git submodule update --init --recursive
        if ($LASTEXITCODE) { throw 'Submodule initialization failed.' }
    }
    if (!(Test-Path 'external/vcpkg/vcpkg.exe')) {
        & .\external\vcpkg\bootstrap-vcpkg.bat -disableMetrics
        if ($LASTEXITCODE) { throw 'vcpkg bootstrap failed.' }
    }
    # vcpkg reads package versions from the baseline commit, and a shallow submodule checkout,
    # as CI makes, contains only the submodule's own commit; the two must be the same.
    $baseline = (Get-Content vcpkg.json -Raw | ConvertFrom-Json).'builtin-baseline'
    $submodule = (& git -C external/vcpkg rev-parse HEAD).Trim()
    if ($baseline -ne $submodule) {
        throw "vcpkg.json's builtin-baseline ($baseline) is not the external/vcpkg submodule's commit ($submodule). Set it to the submodule's commit whenever the submodule moves."
    }
    $options = @()
    if ($Benchmarks) { $options += '-DCOMPOSIA_BUILD_BENCHMARKS=ON' }
    & cmake --preset $Preset @options
    if ($LASTEXITCODE) { throw 'CMake configure failed.' }
    & cmake --build --preset $Preset
    if ($LASTEXITCODE) { throw 'Build failed.' }
    if ($TestPort) { & "$PSScriptRoot/test-port.ps1" }
    if ($Test) {
        $buildDir = Join-Path $repoRoot "out/build/$Preset"
        $profiles = Join-Path $buildDir 'profiles'
        if ($Preset -eq 'coverage' -and (Test-Path -LiteralPath $profiles)) {
            Get-ChildItem -LiteralPath $profiles -File -Filter *.profraw | Remove-Item -Force
        }
        $testSuite = if ($TestLabel) { $TestLabel } else { 'all' }
        $resultsPath = Join-Path $buildDir "test-results-$testSuite.xml"
        $testArguments = @('--preset', $Preset, '--output-junit', $resultsPath)
        if ($TestLabel) { $testArguments += @('-L', $TestLabel) }
        & ctest @testArguments
        $testsFailed = $LASTEXITCODE
        if ($Preset -eq 'coverage') {
            # Line, function, and region coverage of the library's own sources, from every test run.
            $llvm = Split-Path (Get-Command clang-cl).Source -Parent
            $data = Join-Path $buildDir 'composia.profdata'
            $raw = @(Get-ChildItem -LiteralPath $profiles -File -Filter *.profraw)
            if (!$raw.Count) { throw 'No coverage profiles were recorded.' }
            & (Join-Path $llvm 'llvm-profdata.exe') merge -sparse $raw.FullName -o $data
            if ($LASTEXITCODE) { throw 'Merging coverage profiles failed.' }
            $binaries = @(Get-ChildItem (Join-Path $buildDir 'tests') -File -Filter *.exe)
            if (!$binaries.Count) { throw 'No coverage test executables were built.' }
            $objects = @($binaries[0].FullName) + @($binaries | Select-Object -Skip 1 | ForEach-Object { '-object', $_.FullName })
            # A checkout can itself be under external or out. Include only this project's library trees.
            $roots = @('src', 'include')
            if (Select-String -LiteralPath "$buildDir/CMakeCache.txt" -Pattern '^COMPOSIA_BUILD_CONTROLS:BOOL=(ON|TRUE|YES|1)$' -Quiet) {
                $roots += 'controls/src', 'controls/include'
            }
            $sources = (Resolve-Path -LiteralPath $roots).Path
            $filter = @("-instr-profile=$data", '-sources') + $sources
            $llvmCov = Join-Path $llvm 'llvm-cov.exe'
            # Unlinked sources are absent from LLVM's report, even when every listed file is covered.
            $export = & $llvmCov export @objects -summary-only @filter
            if ($LASTEXITCODE -or !$export) { throw 'Exporting coverage failed.' }
            $coverage = ($export | ConvertFrom-Json).data[0]
            if (!$coverage.totals.lines.count) { throw 'The coverage report contains no library lines.' }
            $reported = $coverage.files | Where-Object { $_.summary.lines.count -gt 0 } | ForEach-Object { $_.filename }
            $missing = Get-ChildItem -LiteralPath $sources -Recurse -File -Filter *.cpp |
                Where-Object { $reported -notcontains $_.FullName }
            if ($missing) { throw "Missing coverage for: $($missing.FullName -join ', ')" }
            & $llvmCov show @objects -format=html "-output-dir=$(Join-Path $buildDir 'coverage-html')" @filter
            if ($LASTEXITCODE) { throw 'Writing coverage HTML failed.' }
            $summary = & $llvmCov report @objects @filter
            if ($LASTEXITCODE -or !$summary) { throw 'Reporting coverage failed.' }
            $summary | Set-Content -Encoding utf8 (Join-Path $buildDir 'coverage.txt')
            $summary
            & $llvmCov report @objects -show-functions @filter |
                Set-Content -Encoding utf8 (Join-Path $buildDir 'coverage-functions.txt')
            if ($LASTEXITCODE) { throw 'Reporting function coverage failed.' }
            Write-Output "Coverage report: $(Join-Path $buildDir 'coverage-html\index.html')"
        }
        if ($testsFailed) { throw 'Tests failed.' }
    }
} finally {
    Pop-Location
}
