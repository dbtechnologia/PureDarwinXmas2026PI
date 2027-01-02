#!/bin/sh
# Runs the kernel's own console code, from this repository's XNU patch, over a
# picture in memory: the boot log must fill the pages 1 / 2, 3 / 4, 5 / 6.
#
#   boot_pages_test.sh PUREDARWIN_CHECKOUT [LOG PPM_DIRECTORY]
#
# With a log, it also writes one picture for each page.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
console=src/Kernel/xnu/osfmk/console
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/$console"
for file in video_console.c iso_font.c; do
	git -C "$1" show "HEAD:$console/$file" >"$tmp/$console/$file"
done
(cd "$tmp" && git init -q && git apply --include="$console/video_console.c" \
	"$here/../../patches/puredarwin-bcm2837-xnu-board.patch")
sed -n '/^struct vc_info vinfo;/,/^ \* Video Console (Back-End)/p' "$tmp/$console/video_console.c" |
	sed '$d' | sed '$d' >"$tmp/front.inc"
${CC:-cc} -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wno-unused -I"$tmp" -I"$tmp/$console" \
	-o "$tmp/test" "$here/boot_pages_test.c"
shift
"$tmp/test" "$@"
