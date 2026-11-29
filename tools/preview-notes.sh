#!/bin/sh
# Run from any directory: preview-notes.sh FONT_DIR INPUT.md OUTPUT.png [--check] [--page=N]
set -eu
if [ "$#" -lt 3 ] || [ "$#" -gt 5 ]; then
    echo 'Usage: preview-notes.sh FONT_DIR INPUT.md OUTPUT.png [--check] [--page=N]' >&2
    exit 2
fi
root=$(CDPATH='' cd -- "$(dirname "$0")/.." && pwd)
font_dir=$(CDPATH='' cd -- "$1" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
${CC:-cc} ${CFLAGS:--O2} -I"$root/third_party/stb" -I"$root/third_party/md4c" \
    "-DFONT_DIR=\"$font_dir/\"" "$root/src/test/notes_render.c" "$root/src/ui/note_markdown.c" \
    "$root/third_party/md4c/md4c.c" "$root/third_party/md4c/entity.c" -lm -o "$work/notes-render"
input=$2 output=$3
shift 3
result=0
"$work/notes-render" "$input" "$work/page.raw" "$@" || result=$?
if [ -f "$work/page.raw" ]; then python3 "$root/tools/fbshot.py" "$work/page.raw" "$output"; fi
exit "$result"
