<#
.SYNOPSIS
  Build the RammsRtps native library (ramms_rtps_native + espp's host library) into
  ThirdParty/install/<Platform>, from the sources pinned in versions.txt, on a Windows
  host: Win64 (MSVC), or Linux / LinuxArm64 (cross-compiled with Unreal's Linux toolchain,
  for packaging those platforms from Windows). On macOS or Linux, run build.sh.

.DESCRIPTION
  Run once after cloning, and again whenever versions.txt or ramms_rtps_native/ changes:
  RammsRtps.Build.cs compares install/<Platform>/INSTALLED.txt with them and stops the
  build when they differ. Each platform has its own install; build every platform you
  build or package Unreal for.

  Sources are fetched into ThirdParty/src (git-ignored) at the pinned commits. To build
  against a local checkout instead (an espp branch under review), pass -EsppSource or
  -RammpRtpsSource: the checkout's HEAD must then be the pinned commit, or the Unreal
  build refuses the install, unless -AllowUnpinned (its INSTALLED.txt then says so and
  Build.cs only warns).

  Win64 is built with the MSVC toolset Unreal builds with, not simply the newest installed: a
  library built with a newer toolset's STL needs symbols the older runtime Unreal links lacks
  (LNK2019 __std_min_element_8u, with 14.51 next to Unreal 5.8's 14.50). The script picks it as
  UnrealBuildTool does, from the engine's Config/Windows/Windows_SDK.json (its preferred and banned
  versions); the engine is the one the project's .uproject names, or -EngineDir. -VcToolsVersion
  picks one by hand (a folder name under VC/Tools/MSVC, e.g. 14.50.35717).

.EXAMPLE
  ./build.ps1
.EXAMPLE
  ./build.ps1 -Platform LinuxArm64
.EXAMPLE
  ./build.ps1 -EsppSource C:/src/espp
.EXAMPLE
  ./build.ps1 -VcToolsVersion 14.50.35717
#>
param(
  [ValidateSet("Win64", "Linux", "LinuxArm64")] [string] $Platform = "Win64",
  [string] $EsppSource = "",
  [string] $RammpRtpsSource = "",
  [switch] $AllowUnpinned,
  # Win64: the engine whose MSVC toolset to match (default: the project's, from its .uproject).
  [string] $EngineDir = "",
  # Win64: an MSVC toolset by hand (a folder under VC/Tools/MSVC), instead of the engine's choice.
  [string] $VcToolsVersion = ""
)

$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path

# Run a native command, judged by its exit code alone: Windows PowerShell 5.1 turns a
# native tool's stderr (a CMake warning, git's progress) into errors that "Stop" would throw.
function Invoke-Checked([string] $what, [scriptblock] $command) {
  $previous = $ErrorActionPreference
  $ErrorActionPreference = "Continue"
  # To the host, not the pipeline: a function's pipeline output is its return value.
  try { & $command 2>&1 | ForEach-Object { Write-Host "$_" } }
  finally { $ErrorActionPreference = $previous }
  if ($LASTEXITCODE -ne 0) { throw "$what failed (exit code $LASTEXITCODE)" }
}

# --- pinned versions --------------------------------------------------------------------
$versions = @{}
Get-Content (Join-Path $here "versions.txt") | ForEach-Object {
  if ($_ -match '^\s*([A-Z_]+)\s*=\s*(\S+)\s*$') { $versions[$Matches[1]] = $Matches[2] }
}
foreach ($key in "ESPP_REPOSITORY", "ESPP_REF", "RAMMP_RTPS_REPOSITORY", "RAMMP_RTPS_REF") {
  if (-not $versions.ContainsKey($key)) { throw "versions.txt has no $key" }
}

# espp submodules its host library compiles (the rest are ESP-IDF only).
$esppSubmodules = @(
  "components/cdr/detail/cdr", "components/cli/detail/cli", "components/csv/detail/csv2",
  "components/format/detail/fmt", "components/hid-rp/detail/hid-rp",
  "components/reflect_cpp/detail/reflect-cpp", "components/serialization/detail/alpaca",
  "components/state_machine/detail/magic_enum", "components/tabulate/detail/tabulate")

function Get-Pinned([string] $name, [string] $repo, [string] $ref, [string[]] $submodules) {
  $dir = Join-Path $here "src/$name"
  if (-not (Test-Path (Join-Path $dir ".git"))) {
    Invoke-Checked "clone $name" { git clone --quiet --filter=blob:none $repo $dir }
  }
  Invoke-Checked "fetch $name" { git -C $dir fetch --quiet origin $ref }
  Invoke-Checked "checkout $name" { git -C $dir -c advice.detachedHead=false checkout --quiet $ref }
  if ($submodules.Count -gt 0) {
    Invoke-Checked "submodules of $name" { git -C $dir submodule update --init --depth 1 --quiet -- @submodules }
  }
  return $dir
}

function Get-Head([string] $dir) {
  $sha = (git -C $dir rev-parse HEAD).Trim()
  $dirty = (git -C $dir status --porcelain --untracked-files=no)
  if ($dirty) { $sha += "-dirty" }
  return $sha
}

if ($EsppSource) { $espp = (Resolve-Path $EsppSource).Path }
else { $espp = Get-Pinned "espp" $versions.ESPP_REPOSITORY $versions.ESPP_REF $esppSubmodules }
if ($RammpRtpsSource) { $rammpRtps = (Resolve-Path $RammpRtpsSource).Path }
else { $rammpRtps = Get-Pinned "rammp-rtps" $versions.RAMMP_RTPS_REPOSITORY $versions.RAMMP_RTPS_REF @() }

$esppHead = Get-Head $espp
$rammpHead = Get-Head $rammpRtps
$unpinned = ($esppHead -ne $versions.ESPP_REF) -or ($rammpHead -ne $versions.RAMMP_RTPS_REF)
if ($unpinned -and -not $AllowUnpinned) {
  throw "Sources are not the pinned commits (espp $esppHead, rammp-rtps $rammpHead; versions.txt " +
        "$($versions.ESPP_REF) / $($versions.RAMMP_RTPS_REF)). Check out the pinned commits, update " +
        "versions.txt, or pass -AllowUnpinned for a local experiment."
}

# --- build ------------------------------------------------------------------------------
# Win64: MSVC's environment (vcvars64) with Ninja: Release only, as Unreal links it. (The
# Visual Studio generator's compiler check links a Debug program, which needs the debug CRT.)
function Get-VsRoot {
  $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio/Installer/vswhere.exe"
  if (-not (Test-Path $vswhere)) { throw "vswhere.exe not found: install Visual Studio 2022 or 2026 with C++" }
  return (& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath)
}

# The engine the project builds with: -EngineDir, or the .uproject's EngineAssociation (an
# installed engine, "5.8", or a source build's id), as the launcher and UnrealVersionSelector
# register them. $null when it cannot be found.
function Find-EngineDir {
  if ($EngineDir) { return (Resolve-Path $EngineDir).Path }
  $dir = Split-Path -Parent (Split-Path -Parent $here)  # ThirdParty -> RammsRtps -> its parent
  $uproject = $null
  for ($i = 0; $i -lt 4 -and $dir -and -not $uproject; $i++) {
    $uproject = Get-ChildItem -Path $dir -Filter *.uproject -File -ErrorAction SilentlyContinue | Select-Object -First 1
    $dir = Split-Path -Parent $dir
  }
  if (-not $uproject) { return $null }
  $association = (Get-Content $uproject.FullName -Raw | ConvertFrom-Json).EngineAssociation
  if (-not $association) { return $null }
  $installed = Get-ItemProperty "HKLM:\SOFTWARE\EpicGames\Unreal Engine\$association" -ErrorAction SilentlyContinue
  if ($installed -and $installed.InstalledDirectory) { return $installed.InstalledDirectory }
  $builds = Get-ItemProperty "HKCU:\Software\Epic Games\Unreal Engine\Builds" -ErrorAction SilentlyContinue
  if ($builds -and $builds.$association) { return $builds.$association }
  $default = Join-Path $env:ProgramFiles "Epic Games\UE_$association"
  if (Test-Path $default) { return $default }
  return $null
}

# "14.50.35717-14.50.99999" holds $v?
function Test-InRange([version] $v, [string] $range) {
  $lo, $hi = $range.Split("-")
  return ($v -ge [version]$lo) -and ($v -le [version]$hi)
}

# The MSVC toolset folder (under VC/Tools/MSVC) to build with: the one UnrealBuildTool picks.
# UBT goes by the compiler's own version (cl.exe's, as 14.<minor>.<build>; the folder name can be
# older), takes the first of the engine's preferred ranges that an installed, unbanned toolset is
# in, and the newest toolset in it; with none preferred, the newest unbanned one.
function Select-VcTools {
  $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio/Installer/vswhere.exe"
  $roots = & $vswhere -all -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
  $toolsets = @()
  foreach ($root in $roots) {
    foreach ($folder in Get-ChildItem -Path (Join-Path $root "VC/Tools/MSVC") -Directory -ErrorAction SilentlyContinue) {
      $cl = Join-Path $folder.FullName "bin/Hostx64/x64/cl.exe"
      if (-not (Test-Path $cl)) { continue }
      # The numeric parts, not FileVersion's text, which can carry a suffix ("19.29.30159.0 built by: ...").
      $info = (Get-Item $cl).VersionInfo
      $toolsets += [pscustomobject]@{ Root = $root; Folder = $folder.Name; Version = [version]"14.$($info.FileMinorPart).$($info.FileBuildPart)" }
    }
  }
  if (-not $toolsets) { throw "no MSVC toolset found: install Visual Studio's C++ x64 tools" }
  if ($VcToolsVersion) {
    $pick = $toolsets | Where-Object { $_.Folder -eq $VcToolsVersion } | Select-Object -First 1
    if (-not $pick) { throw "-VcToolsVersion ${VcToolsVersion}: not installed (have $(($toolsets.Folder | Sort-Object -Unique) -join ', '))" }
    return $pick
  }
  $engine = Find-EngineDir
  $sdkJson = if ($engine) { Join-Path $engine "Engine/Config/Windows/Windows_SDK.json" } else { $null }
  if (-not $sdkJson -or -not (Test-Path $sdkJson)) {
    $pick = $toolsets | Sort-Object Version -Descending | Select-Object -First 1
    Write-Warning ("Unreal's MSVC choice is unknown (no engine found: pass -EngineDir): building with the newest, $($pick.Folder). " +
      "If Unreal builds with an older one, the module will not link (LNK2019 __std_*): then pass -VcToolsVersion.")
    return $pick
  }
  $sdk = Get-Content $sdkJson -Raw | ConvertFrom-Json
  $allowed = $toolsets | Where-Object {
    $v = $_.Version
    (-not $sdk.MinimumVisualCppVersion -or $v -ge [version]$sdk.MinimumVisualCppVersion) -and
    -not ($sdk.BannedVisualCppVersions | Where-Object { Test-InRange $v $_ })
  }
  foreach ($range in $sdk.PreferredVisualCppVersions) {
    $pick = $allowed | Where-Object { Test-InRange $_.Version $range } | Sort-Object Version -Descending | Select-Object -First 1
    if ($pick) { return $pick }
  }
  $pick = $allowed | Sort-Object Version -Descending | Select-Object -First 1
  if (-not $pick) { throw "no installed MSVC toolset is one Unreal ($engine) allows: see its Config/Windows/Windows_SDK.json" }
  return $pick
}

function Import-VcVars {
  $tools = Select-VcTools
  if ($env:VCToolsInstallDir) {
    # Already in an MSVC environment (a Developer prompt): used as it is, but say when it is not
    # the toolset Unreal builds with.
    $current = Split-Path -Leaf $env:VCToolsInstallDir.TrimEnd('\', '/')
    if ($current -ne $tools.Folder) {
      Write-Warning "This shell's MSVC toolset is $current; Unreal builds with $($tools.Folder). Run from a plain shell (or pass -VcToolsVersion $current to mean it)."
    }
    $script:vcToolset = $current
    return
  }
  $vcvars = Join-Path $tools.Root "VC/Auxiliary/Build/vcvars64.bat"
  if (-not (Test-Path $vcvars)) { throw "vcvars64.bat not found" }
  Write-Host "MSVC toolset $($tools.Folder) (cl $($tools.Version)), as Unreal builds with"
  # 2>nul: vcvars looks for vswhere on PATH first and says so on stderr.
  cmd /c "`"$vcvars`" -vcvars_ver=$($tools.Folder) >nul 2>nul && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
  }
  if (-not $env:VCToolsInstallDir) { throw "vcvars64.bat -vcvars_ver=$($tools.Folder) set up no MSVC environment" }
  $script:vcToolset = $tools.Folder
}

# Linux and LinuxArm64: cross-compiled with Unreal's own Linux toolchain (clang + libc++, set
# up by LINUX_MULTIARCH_ROOT as for any Windows->Linux Unreal build), so the library's C++
# runtime is the one the Unreal module links: the facade's header passes std::string,
# std::vector and std::function across. libc++ and libc++abi are linked statically into the
# tools, so they run on a device as they are. The flags follow URLab's
# Scripts/build_all_linux_cross.ps1.
$cmakeArgs = @()
$vcToolset = $null
if ($Platform -eq "Win64") {
  Import-VcVars
} else {
  $triple = @{ Linux = "x86_64-unknown-linux-gnu"; LinuxArm64 = "aarch64-unknown-linux-gnueabi" }[$Platform]
  $processor = @{ Linux = "x86_64"; LinuxArm64 = "aarch64" }[$Platform]
  if (-not $env:LINUX_MULTIARCH_ROOT) {
    throw "LINUX_MULTIARCH_ROOT is not set: install Unreal's Linux cross toolchain for UE 5.8 " +
          "(v26_clang-20.1.8-rockylinux8), which sets it, then open a new shell."
  }
  $tc = (Join-Path $env:LINUX_MULTIARCH_ROOT $triple).Replace('\', '/')
  if (-not (Test-Path "$tc/bin/clang++.exe")) { throw "no clang++ in $tc/bin: LINUX_MULTIARCH_ROOT points at an incomplete toolchain" }
  # CMake and Ninja from Visual Studio when they are not on PATH (not MSVC's environment: clang
  # must not see its INCLUDE and LIB).
  $vsCmake = Join-Path (Get-VsRoot) "Common7/IDE/CommonExtensions/Microsoft/CMake"
  foreach ($tool in @(@("cmake", "$vsCmake/CMake/bin"), @("ninja", "$vsCmake/Ninja"))) {
    if (-not (Get-Command $tool[0] -ErrorAction SilentlyContinue)) {
      if (-not (Test-Path $tool[1])) { throw "$($tool[0]) not found: put it on PATH, or install Visual Studio's C++ CMake tools" }
      $env:PATH = "$($tool[1]);$env:PATH"
    }
  }
  $flags = "--target=$triple --sysroot=$tc -fPIC -Qunused-arguments -Wno-unknown-warning-option"
  $cxxFlags = "$flags -stdlib=libc++ -nostdinc++ -isystem $tc/include/c++/v1"
  $ldFlags = "--target=$triple --sysroot=$tc -stdlib=libc++ -fuse-ld=lld -L$tc/lib64 -lc++abi -lpthread"
  $cmakeArgs = @(
    "-DCMAKE_SYSTEM_NAME=Linux", "-DCMAKE_SYSTEM_PROCESSOR=$processor",
    # C too: espp's host project enables it.
    "-DCMAKE_C_COMPILER=$tc/bin/clang.exe", "-DCMAKE_C_FLAGS=$flags",
    "-DCMAKE_CXX_COMPILER=$tc/bin/clang++.exe", "-DCMAKE_AR=$tc/bin/llvm-ar.exe", "-DCMAKE_RANLIB=$tc/bin/llvm-ranlib.exe",
    "-DCMAKE_CXX_FLAGS=$cxxFlags", "-DCMAKE_EXE_LINKER_FLAGS=$ldFlags",
    "-DCMAKE_SYSROOT=$tc", "-DCMAKE_FIND_ROOT_PATH=$tc",
    "-DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER", "-DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY",
    "-DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY")
  Write-Host "Cross-compiling for $Platform with $tc"
}

$build = Join-Path $here "build/$Platform"
$install = Join-Path $here "install/$Platform"
# Installed into a staging folder and swapped in only once everything succeeded: a failed
# build keeps the working install (rather than leaving none, which compiles RTPS out).
$staging = Join-Path $here "install/$Platform.staging"
if (Test-Path $staging) { Remove-Item -Recurse -Force $staging }

$facade = Join-Path $here "ramms_rtps_native"
Invoke-Checked "configure" {
  cmake -S $facade -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release `
    "-DESPP_SOURCE_DIR=$espp" "-DRAMMP_RTPS_SOURCE_DIR=$rammpRtps" "-DCMAKE_INSTALL_PREFIX=$install" @cmakeArgs
}
Invoke-Checked "build" { cmake --build $build --parallel }
Invoke-Checked "install" { cmake --install $build --prefix $staging }

# --- record what was built (RammsRtps.Build.cs reads this) --------------------------------
. (Join-Path $here "facade_hash.ps1")
$facadeHash = Get-FacadeHash $facade
$lines = @(
  "ESPP_REF=$esppHead",
  "RAMMP_RTPS_REF=$rammpHead",
  "FACADE_HASH=$facadeHash",
  "UNPINNED=$([int][bool]$unpinned)")
# Which MSVC built it (Win64): for whoever reads the install; Build.cs does not check it.
if ($vcToolset) { $lines += "MSVC_TOOLSET=$vcToolset" }
Set-Content -Path (Join-Path $staging "INSTALLED.txt") -Value $lines -Encoding ascii
if (Test-Path $install) { Remove-Item -Recurse -Force $install }
Move-Item -Path $staging -Destination $install
Write-Host "Installed $Platform into $install"
$lines | ForEach-Object { Write-Host "  $_" }
