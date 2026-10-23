#!/bin/sh
set -eu

source_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
host_build_dir=${HOST_BUILD_DIR:-}
if [ -z "$host_build_dir" ]; then
    echo "Set HOST_BUILD_DIR to a fresh absolute output directory outside the source package." >&2
    exit 2
fi
case "$host_build_dir" in
    /*) ;;
    *) echo "HOST_BUILD_DIR must be absolute." >&2; exit 2 ;;
esac
host_parent=$(dirname -- "$host_build_dir")
host_leaf=$(basename -- "$host_build_dir")
if [ ! -d "$host_parent" ]; then
    echo "The parent of HOST_BUILD_DIR must already exist: $host_parent" >&2
    exit 2
fi
host_parent=$(CDPATH= cd -- "$host_parent" && pwd -P)
host_build_dir="$host_parent/$host_leaf"
case "$host_build_dir" in
    "$source_dir"|"$source_dir"/*)
        echo "HOST_BUILD_DIR must be outside the source package." >&2
        exit 2
        ;;
esac
if [ -e "$host_build_dir" ]; then
    echo "HOST_BUILD_DIR must be fresh and must not already exist: $host_build_dir" >&2
    exit 2
fi

host_cc=${HOST_CC:-/usr/bin/gcc}
if [ ! -x "$host_cc" ]; then
    echo "Host compiler is not executable: $host_cc" >&2
    exit 2
fi
mkdir "$host_build_dir"
mkdir "$host_build_dir/tmp" "$host_build_dir/home" "$host_build_dir/cache" \
    "$host_build_dir/data" "$host_build_dir/config" "$host_build_dir/state"
HOME="$host_build_dir/home"
TMPDIR="$host_build_dir/tmp"
TMP="$TMPDIR"
TEMP="$TMPDIR"
XDG_CACHE_HOME="$host_build_dir/cache"
XDG_DATA_HOME="$host_build_dir/data"
XDG_CONFIG_HOME="$host_build_dir/config"
XDG_STATE_HOME="$host_build_dir/state"
export HOME TMPDIR TMP TEMP XDG_CACHE_HOME XDG_DATA_HOME XDG_CONFIG_HOME XDG_STATE_HOME
binary="$host_build_dir/callback_probe_host_test"
"$host_cc" -std=c11 -O0 -Wall -Wextra -Werror \
    -I"$source_dir/host/include" \
    "$source_dir/host/host_test.c" -o "$binary"
"$binary"
