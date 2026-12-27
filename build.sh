#!/bin/sh
# Build SPLASH LAB launcher: native (tests) + arm32 (Gen1) + arm64 (Gen2)
set -e
cd "$(dirname "$0")"
ZIG="${ZIG:-$HOME/workspace/mpc-eq8/mpc-plugin-builder-sdk-main/.sdk-tools/zigenv/bin/python-zig}"
mkdir -p build dist/splash-lab/assets
gcc -std=c11 -O2 -Wall -Wextra -o build/splash-lab-native src/main.c -lm
"$ZIG" cc -target arm-linux-musleabihf -mcpu=cortex_a17 -std=c11 -O2 -Wall -Wextra -static -s \
  -o dist/splash-lab/splash-lab-arm32 src/main.c -lm
"$ZIG" cc -target aarch64-linux-musl -mcpu=cortex_a55 -std=c11 -O2 -Wall -Wextra -static -s \
  -o dist/splash-lab/splash-lab-arm64 src/main.c -lm
cp assets/screen.bgra assets/textures.bgra assets/knob.rgba assets/font.raw assets/icon.png assets/gorilla.rgba assets/text_underdog.rgba assets/text_splashlab.rgba dist/splash-lab/assets/
cp assets/icon.png dist/splash-lab/icon.png
cp button.png dist/splash-lab/button.png
cp assets/default-wallpaper.jpg dist/splash-lab/UNDERDOG-default.jpg
cp splash-lab.sh dist/splash-lab/splash-lab.sh
cp launcher.json README.md INSTALL.txt LICENSE THIRD_PARTY_NOTICES.md rotation.txt touch_rotation.txt dist/splash-lab/
chmod +x dist/splash-lab/splash-lab-arm32 dist/splash-lab/splash-lab-arm64 dist/splash-lab/splash-lab.sh
echo BUILD OK
