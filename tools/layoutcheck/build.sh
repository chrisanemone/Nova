#!/bin/sh
# build.sh SRC_DIR OUT [extra cflags]: compile Nova's layout core natively against stubs
H=$(cd "$(dirname "$0")" && pwd)
gcc -std=gnu99 -O2 -w -Wno-error=implicit-function-declaration -I"$H/inc" -I"$1" \
    -include "$H/inc/stub.h" $3 -o "$2" \
    "$H/driver.c" "$H/stubs.c" "$1/layout.c" "$1/markdown.c" "$1/buffer.c" $([ -f "$1/bone.c" ] && echo "$1/bone.c")
