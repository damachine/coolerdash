#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
cd "$1"

awk '
function emit(file,    line, result) {
    while ((result = (getline line < file)) > 0) {
        if (line ~ /^ *<!-- @include [a-z0-9.\/-]+ -->$/) {
            sub(/^ *<!-- @include /, "", line)
            sub(/ -->$/, "", line)
            emit(line)
        } else {
            if (file == "../config.json")
                gsub(/</, "\\u003c", line)
            print line
        }
    }
    if (result < 0) {
        print "Cannot read UI source: " file > "/dev/stderr"
        exit 1
    }
    close(file)
}
BEGIN { emit("index.html") }
'
