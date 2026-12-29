#!/bin/sh
# Builds "G5 Sensors.app" on a Power Mac G5 with Xcode 2.5:
#
#     ./build.sh [FOLDER]     into FOLDER, else next to this script
#
# CC, ARCH and EXTRA (more compiler flags) can be set from outside.
here=`dirname "$0"`
app="${1:-$here}/G5 Sensors.app"
[ -z "$ARCH" ] && [ "`uname -p`" = powerpc ] && ARCH="-arch ppc -mcpu=G5 -mdynamic-no-pic"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources" &&
${CC:-cc} $ARCH -std=c99 -Os -Wall -Wextra $EXTRA -o "$app/Contents/MacOS/G5 Sensors" \
    "$here/src/sensors.c" "$here/src/main.m" -framework Cocoa -framework IOKit &&
cp "$here/src/Info.plist" "$app/Contents/Info.plist" &&
cp "$here/LICENSE" "$app/Contents/Resources/LICENSE" &&
echo "built $app"
