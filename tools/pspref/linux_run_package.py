# SPDX-License-Identifier: MIT
"""Write an executable Linux package using the Steam Deck's base utilities."""
from pathlib import Path
import re
import shlex
import tarfile


HEADER = r'''#!/bin/sh
# PSPLLR self-contained player package. Saves and image choices use normal
# XDG/HOME or explicit PSPLLR profile paths outside this private extraction.
umask 077
extract=
group=
waiter=
interrupted=0
status=0
die() { printf '%s\n' "PSPLLR package: $*" >&2; exit 2; }
for utility in tar tail mktemp stat id setsid sleep rm mkdir; do
    command -v "$utility" >/dev/null 2>&1 || die "Missing system utility: $utility"
done
cleanup() {
    status=$?
    trap - 0
    trap '' HUP INT TERM
    if [ -n "$group" ]; then
        # This ID was written by the new setsid session itself, never supplied
        # by an environment variable or assumed to equal the setsid waiter PID.
        kill -TERM -- "-$group" 2>/dev/null || :
        while kill -0 -- "-$group" 2>/dev/null; do sleep 0.2; done
    elif [ -n "$waiter" ]; then
        kill -TERM "$waiter" 2>/dev/null || :
    fi
    if [ -n "$waiter" ]; then wait "$waiter" 2>/dev/null || :; fi
    if [ -n "$extract" ]; then
        case "$extract" in
            "$temporary_root"/pspllr-package.*)
                if [ -d "$extract" ] && [ ! -L "$extract" ]; then
                    rm -r -- "$extract" || printf '%s\n' "Could not remove package extraction: $extract" >&2
                fi ;;
            *) printf '%s\n' "Refusing unexpected extraction cleanup: $extract" >&2 ;;
        esac
    fi
    exit "$status"
}
trap cleanup 0
trap 'interrupted=129' HUP
trap 'interrupted=130' INT
trap 'interrupted=143' TERM
case "$0" in /*) self=$0 ;; *) self=$PWD/$0 ;; esac
temporary_root=${PSPLLR_PACKAGE_TMPDIR:-${TMPDIR:-/tmp}}
case "$temporary_root" in /*) ;; *) die 'Temporary directory must be absolute' ;; esac
[ -d "$temporary_root" ] && [ -w "$temporary_root" ] && [ -x "$temporary_root" ] || die 'Temporary directory is unavailable'
temporary_root=$(CDPATH= cd -P -- "$temporary_root" && pwd) || die 'Cannot resolve temporary directory'
case "$temporary_root" in /|/proc|/proc/*|/sys|/sys/*|/dev|/dev/*) die 'Unsafe temporary directory' ;; esac
owner=$(stat -c '%u' -- "$temporary_root") || die 'Cannot read temporary directory owner'
current_user=$(id -u) || die 'Cannot read current user'
[ "$owner" = 0 ] || [ "$owner" = "$current_user" ] || die 'Temporary directory has a different owner'
mode=$(stat -c '%a' -- "$temporary_root") || die 'Cannot read temporary directory permissions'
case "$mode" in ''|*[!0-7]*) die 'Invalid temporary directory permissions' ;; esac
permissions=$((0$mode))
if [ $((permissions & 0022)) -ne 0 ] && [ $((permissions & 01000)) -eq 0 ]; then
    die 'Shared writable temporary directories must have the sticky bit'
fi
extract=$(mktemp -d "$temporary_root/pspllr-package.XXXXXXXXXX") || die 'Cannot create private extraction'
tail -c +@PAYLOAD_OFFSET@ -- "$self" | tar -xzf - -C "$extract" || die 'Cannot extract player package'
[ "$interrupted" -eq 0 ] || exit "$interrupted"
entry=$extract/app/@ENTRYPOINT@
[ -f "$entry" ] && [ -x "$entry" ] || die 'Package launcher is missing'
mkdir "$extract/tmp" || die 'Cannot create private temporary directory'
export TMPDIR="$extract/tmp" TEMP="$extract/tmp" TMP="$extract/tmp"
# No library path: every program here names its own library folder, and the system's
# shell and file dialog must not load the packaged libraries.
# Play starts the runtime and then closes its launcher host. Keep the whole
# private session alive before deleting its executable, libraries and assets.
setsid --wait /bin/sh -c 'printf "%s\n" "$$" > "$1" || exit 2; shift; exec "$@"' \
    pspllr-package "$extract/session.pid" "$entry" "$@" &
waiter=$!
while [ ! -s "$extract/session.pid" ]; do
    if ! kill -0 "$waiter" 2>/dev/null; then
        if wait "$waiter"; then die 'Package launcher did not start'; else exit $?; fi
    fi
    sleep 0.05
done
IFS= read -r group < "$extract/session.pid" || die 'Cannot read package session ID'
case "$group" in ''|0|1|*[!0-9]*) die 'Invalid package session ID' ;; esac
[ "$group" != "$$" ] || die 'Package session was not isolated'
[ "$interrupted" -eq 0 ] || exit "$interrupted"
if wait "$waiter"; then status=0; else status=$?; fi
[ "$interrupted" -eq 0 ] || exit "$interrupted"
while kill -0 -- "-$group" 2>/dev/null; do
    [ "$interrupted" -eq 0 ] || exit "$interrupted"
    sleep 0.2
done
group=
waiter=
exit "$status"
__PSPLLR_PAYLOAD__
'''


def write(archive, output, files, executable):
    """Stream a trusted staged tree into a relocatable, directly runnable file."""
    archive, output = Path(archive), Path(output)
    if archive.suffix != '.run':
        raise ValueError('Linux player packages use the executable .run suffix')
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_. -]{0,79}', executable):
        raise ValueError('Invalid Linux package launcher name')
    files = list(files)
    if output / executable not in files:
        raise ValueError('Linux package launcher is absent from staging')
    for name in files:
        relative = name.relative_to(output)
        if name.is_symlink() or not name.is_file() or any(ord(c) < 32 for c in relative.as_posix()):
            raise ValueError('Unsafe Linux package file: ' + str(relative))
    template = HEADER.replace('@ENTRYPOINT@', shlex.quote(executable))
    offset = 0
    while True:
        header = template.replace('@PAYLOAD_OFFSET@', str(offset))
        actual = len(header.encode('utf-8')) + 1
        if actual == offset:
            break
        offset = actual
    with archive.open('xb') as stream:
        stream.write(header.encode('utf-8'))
        with tarfile.open(fileobj=stream, mode='w|gz', compresslevel=6, dereference=True) as destination:
            for name in files:
                info = destination.gettarinfo(str(name), arcname='app/' + name.relative_to(output).as_posix())
                info.uid = info.gid = 0
                info.uname = info.gname = ''
                info.mode = 0o755 if info.mode & 0o111 else 0o644
                with name.open('rb') as source:
                    destination.addfile(info, source)
    archive.chmod(0o755)
