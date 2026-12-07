#!/usr/bin/env bash
# Build the RammsRtps native library (ramms_rtps_native + espp's host library) into
# ThirdParty/install/<Platform>, from the sources pinned in versions.txt, on a macOS or Linux
# host. (On Windows, run build.ps1: Win64, and Linux / LinuxArm64 cross-compiled.)
#
# Run once after cloning, and again whenever versions.txt or ramms_rtps_native/ changes:
# RammsRtps.Build.cs compares install/<Platform>/INSTALLED.txt with them and stops the build
# when they differ.
#
#   macOS:   ./build.sh
#            Apple clang (Xcode 15.2 or later, as Unreal 5.8), a universal arm64 + x86_64
#            library for macOS 14.0 and later (Unreal 5.8's deployment target) in install/Mac.
#   Linux:   ./build.sh --engine /path/to/UE_5.8 [--platform Linux|LinuxArm64]
#            Unreal's own bundled clang + libc++ (the C++ runtime the Unreal module links;
#            the library's header passes std::string, std::vector and std::function across),
#            for the host's x86_64 (install/Linux) or cross-compiled for aarch64
#            (install/LinuxArm64, e.g. a Jetson).
#            Without --engine: the system's clang (libc++ when it has it) into
#            install/<Platform>-tools, for the tools only (ramms_rtps_selftest, ramms_rtps_echo,
#            say on a device): Unreal does not read that folder, as it would not link.
#
# Options:
#   --platform Mac|Linux|LinuxArm64   default: this host's
#   --engine <UE_ROOT>                Linux: build with Unreal's toolchain (see above)
#   --espp-source <dir>               build a local espp checkout instead of the pinned one
#   --rammp-rtps-source <dir>         likewise for rammp-rtps
#   --allow-unpinned                  allow sources other than the pinned commits (a local
#                                     experiment; INSTALLED.txt says so and Build.cs only warns)
#   --mac-architectures "<archs>"     default "arm64;x86_64"

set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
platform=""
engine=""
espp_source=""
rammp_source=""
allow_unpinned=0
mac_archs="arm64;x86_64"
mac_deployment_target="14.0" # Engine/Config/Mac/Mac_SDK.json: DeploymentTarget, UE 5.8

while [[ $# -gt 0 ]]; do
  case "$1" in
    --platform) platform="$2"; shift 2 ;;
    --engine) engine="$2"; shift 2 ;;
    --espp-source) espp_source="$2"; shift 2 ;;
    --rammp-rtps-source) rammp_source="$2"; shift 2 ;;
    --allow-unpinned) allow_unpinned=1; shift ;;
    --mac-architectures) mac_archs="$2"; shift 2 ;;
    -h|--help) sed -n '2,30p' "$0"; exit 0 ;;
    *) echo "unknown option: $1 (see --help)" >&2; exit 2 ;;
  esac
done

host="$(uname -s)"
if [[ -z "$platform" ]]; then
  case "$host" in
    Darwin) platform="Mac" ;;
    Linux) [[ "$(uname -m)" == "aarch64" || "$(uname -m)" == "arm64" ]] && platform="LinuxArm64" || platform="Linux" ;;
    *) echo "unsupported host $host: on Windows run build.ps1" >&2; exit 2 ;;
  esac
fi
case "$platform:$host" in
  Mac:Darwin | Linux:Linux | LinuxArm64:Linux) ;;
  *) echo "cannot build $platform on $host (macOS builds Mac; Linux builds Linux and LinuxArm64)" >&2; exit 2 ;;
esac

# --- pinned versions --------------------------------------------------------------------
# (bash 3.2 compatible, macOS's own: no associative arrays.)
version_of() {
  local value
  value="$(grep -E "^[[:space:]]*$1[[:space:]]*=" "$here/versions.txt" | head -1 | sed -E 's/^[^=]*=[[:space:]]*//; s/[[:space:]]+$//')"
  [[ -n "$value" ]] || { echo "versions.txt has no $1" >&2; exit 1; }
  echo "$value"
}
ESPP_REPOSITORY="$(version_of ESPP_REPOSITORY)"
ESPP_REF="$(version_of ESPP_REF)"
RAMMP_RTPS_REPOSITORY="$(version_of RAMMP_RTPS_REPOSITORY)"
RAMMP_RTPS_REF="$(version_of RAMMP_RTPS_REF)"

# espp submodules its host library compiles (the rest are ESP-IDF only): as build.ps1.
espp_submodules=(
  components/cdr/detail/cdr components/cli/detail/cli components/csv/detail/csv2
  components/format/detail/fmt components/hid-rp/detail/hid-rp
  components/reflect_cpp/detail/reflect-cpp components/serialization/detail/alpaca
  components/state_machine/detail/magic_enum components/tabulate/detail/tabulate)

get_pinned() { # name repo ref [submodules...]
  local name="$1" repo="$2" ref="$3"; shift 3
  local dir="$here/src/$name"
  [[ -d "$dir/.git" ]] || git clone --quiet --filter=blob:none "$repo" "$dir"
  git -C "$dir" fetch --quiet origin "$ref"
  git -C "$dir" -c advice.detachedHead=false checkout --quiet "$ref"
  if [[ $# -gt 0 ]]; then git -C "$dir" submodule update --init --depth 1 --quiet -- "$@"; fi
  echo "$dir"
}

get_head() {
  local sha
  sha="$(git -C "$1" rev-parse HEAD)"
  [[ -z "$(git -C "$1" status --porcelain --untracked-files=no)" ]] || sha="$sha-dirty"
  echo "$sha"
}

if [[ -n "$espp_source" ]]; then espp="$(cd "$espp_source" && pwd)"
else espp="$(get_pinned espp "$ESPP_REPOSITORY" "$ESPP_REF" "${espp_submodules[@]}")"; fi
if [[ -n "$rammp_source" ]]; then rammp_rtps="$(cd "$rammp_source" && pwd)"
else rammp_rtps="$(get_pinned rammp-rtps "$RAMMP_RTPS_REPOSITORY" "$RAMMP_RTPS_REF")"; fi

espp_head="$(get_head "$espp")"
rammp_head="$(get_head "$rammp_rtps")"
unpinned=0
[[ "$espp_head" == "$ESPP_REF" && "$rammp_head" == "$RAMMP_RTPS_REF" ]] || unpinned=1
if [[ $unpinned -eq 1 && $allow_unpinned -eq 0 ]]; then
  echo "Sources are not the pinned commits (espp $espp_head, rammp-rtps $rammp_head; versions.txt" \
       "$ESPP_REF / $RAMMP_RTPS_REF). Check out the pinned commits, update versions.txt, or pass" \
       "--allow-unpinned for a local experiment." >&2
  exit 1
fi

# --- toolchain --------------------------------------------------------------------------
cmake_args=(-DCMAKE_BUILD_TYPE=Release "-DESPP_SOURCE_DIR=$espp" "-DRAMMP_RTPS_SOURCE_DIR=$rammp_rtps")
install_name="$platform"
if [[ "$platform" == "Mac" ]]; then
  cmake_args+=("-DCMAKE_OSX_DEPLOYMENT_TARGET=$mac_deployment_target" "-DCMAKE_OSX_ARCHITECTURES=$mac_archs")
elif [[ -n "$engine" ]]; then
  # Unreal's bundled Linux toolchain (HostLinux/Linux_x64/v*_clang-*), as URLab's
  # third_party/build_all.sh --engine does; the highest version when there are several. Its
  # clang runs on the x86_64 host and targets either triple's sysroot (aarch64: a cross build).
  triple="x86_64-unknown-linux-gnu"; processor="x86_64"
  if [[ "$platform" == "LinuxArm64" ]]; then triple="aarch64-unknown-linux-gnueabi"; processor="aarch64"; fi
  sdk="$engine/Engine/Extras/ThirdPartyNotUE/SDKs/HostLinux/Linux_x64"
  base="$(ls -d "$sdk"/v*_clang-* 2>/dev/null | sort -V | tail -1 || true)"
  bin="$base/x86_64-unknown-linux-gnu/bin"
  sysroot="$base/$triple"
  [[ -n "$base" && -x "$bin/clang++" && -d "$sysroot/include/c++/v1" ]] || { echo "no Unreal toolchain for $triple under $sdk" >&2; exit 1; }
  flags="--target=$triple --sysroot=$sysroot -fPIC -Qunused-arguments -Wno-unknown-warning-option"
  cmake_args+=(
    -DCMAKE_SYSTEM_NAME=Linux "-DCMAKE_SYSTEM_PROCESSOR=$processor"
    "-DCMAKE_C_COMPILER=$bin/clang" "-DCMAKE_C_FLAGS=$flags"
    "-DCMAKE_CXX_COMPILER=$bin/clang++" "-DCMAKE_CXX_FLAGS=$flags -stdlib=libc++ -nostdinc++ -isystem $sysroot/include/c++/v1"
    "-DCMAKE_AR=$bin/llvm-ar" "-DCMAKE_RANLIB=$bin/llvm-ranlib"
    "-DCMAKE_EXE_LINKER_FLAGS=--target=$triple --sysroot=$sysroot -stdlib=libc++ -fuse-ld=lld -L$sysroot/lib64 -lc++abi -lpthread"
    "-DCMAKE_SYSROOT=$sysroot" "-DCMAKE_FIND_ROOT_PATH=$sysroot"
    -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY)
  echo "Unreal's toolchain: $bin, sysroot $sysroot"
else
  # The system's compiler: for the tools on this machine, not for Unreal (its own libc++).
  install_name="$platform-tools"
  if command -v clang++ >/dev/null; then
    cmake_args+=(-DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++)
    if echo '#include <expected>' | clang++ -std=c++23 -stdlib=libc++ -x c++ -fsyntax-only - 2>/dev/null; then
      cmake_args+=("-DCMAKE_CXX_FLAGS=-stdlib=libc++" "-DCMAKE_EXE_LINKER_FLAGS=-stdlib=libc++")
    fi
  fi
  echo "No --engine: building the tools with the system compiler into install/$install_name (not read by Unreal)."
fi
if command -v ninja >/dev/null; then cmake_args+=(-G Ninja); fi

# --- build ------------------------------------------------------------------------------
build="$here/build/$install_name"
install="$here/install/$install_name"
# Installed into a staging folder and swapped in only once everything succeeded: a failed
# build keeps the working install.
staging="$here/install/$install_name.staging"
rm -rf "$staging"
facade="$here/ramms_rtps_native"
cmake -S "$facade" -B "$build" "-DCMAKE_INSTALL_PREFIX=$install" "${cmake_args[@]}"
cmake --build "$build" --parallel
cmake --install "$build" --prefix "$staging"

# --- record what was built (RammsRtps.Build.cs reads this) ------------------------------
# The facade's source hash, as RammsRtps.Build.cs (FacadeHash) and facade_hash.ps1 compute it:
# SHA-256 over every file under ramms_rtps_native (hidden ones included; none under a folder or
# named with a leading dot), in byte order of the '/'-separated relative path, each as its path,
# a newline, then its bytes.
facade_hash() {
  local sha=sha256sum
  command -v sha256sum >/dev/null || sha="shasum -a 256"
  (cd "$1" && find . -type f | sed 's|^\./||' | grep -Ev '(^|/)\.' | LC_ALL=C sort |
    while IFS= read -r rel; do printf '%s\n' "$rel"; cat "$rel"; done) | $sha | cut -d' ' -f1
}
{
  echo "ESPP_REF=$espp_head"
  echo "RAMMP_RTPS_REF=$rammp_head"
  echo "FACADE_HASH=$(facade_hash "$facade")"
  echo "UNPINNED=$unpinned"
} > "$staging/INSTALLED.txt"
rm -rf "$install"
mv "$staging" "$install"
echo "Installed $platform into $install"
sed 's/^/  /' "$install/INSTALLED.txt"
