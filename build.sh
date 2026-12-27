#!/bin/sh
# Build Splash Lab: native test binary + arm32 (Gen 1) + arm64 (Gen 2).
# Requires gcc for the native binary and zig (https://ziglang.org) for the
# static ARM cross builds. Set ZIG=/path/to/zig if zig is not on PATH.
set -e
cd "$(dirname "$0")"
ZIG="${ZIG:-zig}"
mkdir -p build dist/splash-lab/assets
gcc -std=c11 -O2 -Wall -Wextra -o build/splash-lab-native src/main.c -lm
"$ZIG" cc -target arm-linux-musleabihf -mcpu=cortex_a17 -std=c11 -O2 -Wall -Wextra -static -s \
  -o dist/splash-lab/splash-lab-arm32 src/main.c -lm
"$ZIG" cc -target aarch64-linux-musl -mcpu=cortex_a55 -std=c11 -O2 -Wall -Wextra -static -s \
  -o dist/splash-lab/splash-lab-arm64 src/main.c -lm
cp assets/screen.bgra assets/font.raw assets/icon.png assets/gorilla.rgba assets/text_underdog.rgba assets/text_splashlab.rgba dist/splash-lab/assets/
cp assets/icon.png dist/splash-lab/icon.png
cp button.png dist/splash-lab/button.png
cp assets/default-wallpaper.jpg dist/splash-lab/UNDERDOG-default.jpg
cp splash-lab.sh dist/splash-lab/splash-lab.sh
cp launcher.json README.md INSTALL.txt THIRD_PARTY_NOTICES.md rotation.txt touch_rotation.txt dist/splash-lab/
chmod +x dist/splash-lab/splash-lab-arm32 dist/splash-lab/splash-lab-arm64 dist/splash-lab/splash-lab.sh
python3 - <<'PYEOF'
import os, zipfile
out='dist/underdog-splash-lab-launcher-0.2.5.zip'
with zipfile.ZipFile(out,'w',zipfile.ZIP_DEFLATED) as z:
    for root,dirs,files in os.walk('dist/splash-lab'):
        for f in sorted(files):
            path=os.path.join(root,f)
            z.write(path, os.path.relpath(path,'dist'))
print('zip',out)
PYEOF
echo BUILD OK
