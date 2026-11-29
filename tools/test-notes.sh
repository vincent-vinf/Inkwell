#!/bin/sh
# Host-side parser, layout and file-limit regression tests.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT HUP INT TERM
md4c=third_party/md4c
${CC:-cc} ${CFLAGS:-} -std=gnu99 -Wall -Wextra -Isrc/ui -I"$md4c" \
    src/test/note_markdown.c src/ui/note_markdown.c "$md4c/md4c.c" "$md4c/entity.c" \
    -o "$test_dir/test-notes"
"$test_dir/test-notes"
