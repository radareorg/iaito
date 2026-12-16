#!/bin/sh
# Stage the new bundle next to its destination so both renames stay on one volume.
set -eu
source_bundle=${1:?missing source bundle}
destination=${2:?missing destination bundle}
parent=$(dirname "$destination")
mkdir -p "$parent"
stage=$(mktemp -d "$parent/.iaito-install.XXXXXX")
cleanup() {
    if [ -d "$stage/new" ] && { [ -e "$stage/previous" ] || [ -L "$stage/previous" ]; }; then
        mv "$stage/previous" "$destination" || {
            echo "Previous app retained at $stage/previous" >&2
            return
        }
    fi
    rm -rf "$stage"
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
cp -Rp "$source_bundle" "$stage/new"
test -x "$stage/new/Contents/MacOS/iaito"
test -f "$stage/new/Contents/Info.plist"
if [ -e "$destination" ] || [ -L "$destination" ]; then
    mv "$destination" "$stage/previous"
fi
mv "$stage/new" "$destination"
trap - EXIT HUP INT TERM
rm -rf "$stage"
