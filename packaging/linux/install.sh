#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
#
# install the prebuilt wmadecrypt binaries from this release archive.
#
#   ./install.sh              install for the current user (~/.local),
#                             or system-wide (/usr/local) when run as root
#   ./install.sh --prefix DIR install under DIR instead
#   ./install.sh --uninstall  remove a previous install (same prefix rules)

set -eu

here=$(cd "$(dirname "$0")" && pwd)
desktop=io.github.wmadecrypt.desktop
uninstall=0

if [ "$(id -u)" -eq 0 ]; then
    prefix=/usr/local
else
    prefix=$HOME/.local
fi

while [ $# -gt 0 ]; do
    case $1 in
        --prefix) [ $# -ge 2 ] || { echo "--prefix needs a directory" >&2; exit 2; }
                  prefix=$2; shift 2 ;;
        --uninstall) uninstall=1; shift ;;
        -h|--help) sed -n '4,9p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
done

bindir=$prefix/bin
appdir=$prefix/share/applications

if [ "$uninstall" -eq 1 ]; then
    rm -f "$bindir/wmadecrypt" "$bindir/wmadecrypt-gui" "$appdir/$desktop"
    command -v update-desktop-database >/dev/null 2>&1 &&
        update-desktop-database "$appdir" 2>/dev/null || true
    echo "removed wmadecrypt from $prefix"
    exit 0
fi

mkdir -p "$bindir"
install -m 755 "$here/wmadecrypt" "$bindir/wmadecrypt"
echo "installed $bindir/wmadecrypt"

if [ -f "$here/wmadecrypt-gui" ]; then
    install -m 755 "$here/wmadecrypt-gui" "$bindir/wmadecrypt-gui"
    echo "installed $bindir/wmadecrypt-gui"

    # use the full path so the menu entry works even if $bindir is not on PATH.
    mkdir -p "$appdir"
    sed "s|^Exec=wmadecrypt-gui|Exec=$bindir/wmadecrypt-gui|" \
        "$here/$desktop" > "$appdir/$desktop"
    chmod 644 "$appdir/$desktop"
    command -v update-desktop-database >/dev/null 2>&1 &&
        update-desktop-database "$appdir" 2>/dev/null || true
    echo "installed $appdir/$desktop"

    # the gui needs the gtk 3 runtime library, not the -dev package.
    if ! "$bindir/wmadecrypt-gui" --help >/dev/null 2>&1; then
        echo
        echo "note: wmadecrypt-gui could not start. install the gtk 3 runtime:"
        echo "  debian/ubuntu: sudo apt install libgtk-3-0t64   (older releases: libgtk-3-0)"
        echo "  fedora:        sudo dnf install gtk3"
    fi
fi

case ":$PATH:" in
    *":$bindir:"*) ;;
    *) echo; echo "note: $bindir is not on your PATH; open a new terminal or add it." ;;
esac
