#!/usr/bin/env bash
set -euo pipefail

usage() {
    printf '%s\n' 'Usage: Build.sh --bundle DIR --artwork DIR --output DIR [--version VERSION] [--intermediate DIR] [--nuget-config FILE]'
}

workspace=$(realpath -- "$(dirname -- "${BASH_SOURCE[0]}")/../..")
bundle='' artwork='' output='' version='1.0.0' intermediate='' config=''
while (($#)); do
    case "$1" in
        --help|-h) usage; exit 0 ;;
        --bundle|--artwork|--output|--version|--intermediate|--nuget-config)
            (($# >= 2)) || { usage >&2; exit 2; } ;;
        *) usage >&2; exit 2 ;;
    esac
    case "$1" in
        --bundle) bundle=$2 ;;
        --artwork) artwork=$2 ;;
        --output) output=$2 ;;
        --version) version=$2 ;;
        --intermediate) intermediate=$2 ;;
        --nuget-config) config=$2 ;;
    esac
    shift 2
done
[[ -n "$bundle" && -n "$artwork" && -n "$output" ]] || { usage >&2; exit 2; }
cd -- "$workspace"

inside_workspace() {
    local resolved
    resolved=$(realpath -m -- "$(cygpath -au -- "$1")")
    case "$resolved" in
        "$workspace"/*) printf '%s' "$resolved" ;;
        *) printf 'Path must stay inside the workspace: %s\n' "$resolved" >&2; return 1 ;;
    esac
}
win_path() { cygpath -am -- "$1"; }

bundle=$(inside_workspace "$bundle")
artwork=$(inside_workspace "$artwork")
output=$(inside_workspace "$output")
intermediate=$(inside_workspace "${intermediate:-build/client-launcher/compile}")
[[ "$output" != "$bundle" && "$output" != "$artwork" && "$output" != "$intermediate" ]] || {
    printf '%s\n' 'Publish directory must be separate from inputs and compiler outputs.' >&2
    exit 2
}
mkdir -p -- "$output" "$intermediate"
export DOTNET_CLI_HOME="$(win_path .tools/dotnet-home)"
export DOTNET_SKIP_FIRST_TIME_EXPERIENCE=1 DOTNET_CLI_TELEMETRY_OPTOUT=1
export NUGET_PACKAGES="$(win_path .tools/nuget-packages)"
# The tool can run Git Bash in a reduced Windows environment. Retain real
# inherited values when present and use standard Windows locations otherwise.
export ProgramData="${ProgramData:-${PROGRAMDATA:-C:\ProgramData}}"
export ALLUSERSPROFILE="${ALLUSERSPROFILE:-$ProgramData}"
export APPDATA="${APPDATA:-${USERPROFILE}\AppData\Roaming}"
export ProgramFiles="${ProgramFiles:-${PROGRAMFILES:-C:\Program Files}}"
program_files_32=$(printenv "ProgramFiles(x86)" || true)
program_files_32=${program_files_32:-"${SystemDrive:-C:}\Program Files (x86)"}
export MSYS2_ARG_CONV_EXCL='*'

launcher="$(win_path tools/client-launcher/GoldCraftLauncher.csproj)"
bundle="$(win_path "$bundle")"
artwork="$(win_path "$artwork")"
output="$(win_path "$output")"
intermediate="$(win_path "$intermediate")"
props=(
    "-p:LauncherAssets=$bundle" "-p:LauncherArtwork=$artwork"
    "-p:BaseIntermediateOutputPath=$intermediate/obj/"
    "-p:MSBuildProjectExtensionsPath=$intermediate/obj/"
    "-p:BaseOutputPath=$intermediate/bin/"
    "-p:Version=$version" -p:UseSharedCompilation=false
)
offline=()
if [[ -n "$config" ]]; then offline=(--configfile "$(win_path "$config")"); fi
env "ProgramFiles(x86)=$program_files_32" dotnet restore "$launcher" -r win-x64 -p:SelfContained=true "${props[@]}" "${offline[@]}"
env "ProgramFiles(x86)=$program_files_32" dotnet publish "$launcher" --no-restore -c Release -r win-x64 --self-contained true -m:1 -o "$output" "${props[@]}"
