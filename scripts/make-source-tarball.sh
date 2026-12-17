#!/bin/bash
# Make a source tarball of feh-dx from the files tracked by git.
# Local edits are included; build artifacts and untracked files are not.
set -euo pipefail

root=$(cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"

out=${1:-feh-dx-source.tar.gz}
case "$out" in
    /*) ;;
    *) out="$root/$out" ;;
esac

git ls-files -z |
    while IFS= read -r -d '' file; do
        if [ -e "$file" ]; then
            printf '%s\0' "$file"
        fi
    done |
    tar --null -T - --transform='s,^,feh-dx/,' -czf "$out"

echo "Wrote $out"
