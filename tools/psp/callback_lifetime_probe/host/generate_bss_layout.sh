#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu

host_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
source_dir=$(CDPATH= cd -- "$host_dir/.." && pwd -P)
output_dir=${BSS_LAYOUT_OUTPUT_DIR:-}
if [ -z "$output_dir" ]; then
    echo "Set BSS_LAYOUT_OUTPUT_DIR to a fresh absolute directory outside the source package." >&2
    exit 2
fi
case "$output_dir" in
    /*) ;;
    *) echo "BSS_LAYOUT_OUTPUT_DIR must be absolute." >&2; exit 2 ;;
esac
parent=$(dirname -- "$output_dir")
leaf=$(basename -- "$output_dir")
if [ ! -d "$parent" ]; then
    echo "The parent of BSS_LAYOUT_OUTPUT_DIR must already exist: $parent" >&2
    exit 2
fi
parent=$(CDPATH= cd -- "$parent" && pwd -P)
output_dir="$parent/$leaf"
case "$output_dir" in
    "$source_dir"|"$source_dir"/*)
        echo "BSS_LAYOUT_OUTPUT_DIR must be outside the source package." >&2
        exit 2
        ;;
esac
if [ -e "$output_dir" ]; then
    echo "BSS_LAYOUT_OUTPUT_DIR must be fresh: $output_dir" >&2
    exit 2
fi

mkdir "$output_dir"
mkdir "$output_dir/home" "$output_dir/tmp" "$output_dir/cache" \
    "$output_dir/data" "$output_dir/config" "$output_dir/state" \
    "$output_dir/appdata" "$output_dir/localappdata" "$output_dir/profile"
HOME="$output_dir/home"
TMPDIR="$output_dir/tmp"
TEMP="$output_dir/tmp"
TMP="$output_dir/tmp"
XDG_CACHE_HOME="$output_dir/cache"
XDG_DATA_HOME="$output_dir/data"
XDG_CONFIG_HOME="$output_dir/config"
XDG_STATE_HOME="$output_dir/state"
APPDATA="$output_dir/appdata"
LOCALAPPDATA="$output_dir/localappdata"
USERPROFILE="$output_dir/profile"
export HOME TMPDIR TEMP TMP XDG_CACHE_HOME XDG_DATA_HOME XDG_CONFIG_HOME XDG_STATE_HOME
export APPDATA LOCALAPPDATA USERPROFILE

cc=${HOST_CC:-/usr/bin/gcc}
if [ ! -x "$cc" ]; then
    echo "Host compiler is not executable: $cc" >&2
    exit 2
fi
"$cc" -std=c11 -O0 -Wall -Wextra -Werror \
    -I"$host_dir/include" "$host_dir/bss_layout.c" \
    -o "$output_dir/bss_layout"
"$output_dir/bss_layout" > "$output_dir/layout.json"
generator_sha256=$(sha256sum "$output_dir/bss_layout" | awk '{print $1}')
layout_sha256=$(sha256sum "$output_dir/layout.json" | awk '{print $1}')
printf '{"status":"generated","layout":"%s/layout.json","layout_sha256":"%s","generator":"%s/bss_layout","generator_sha256":"%s"}\n' \
    "$output_dir" "$layout_sha256" "$output_dir" "$generator_sha256"
