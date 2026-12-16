#!/bin/sh
# Builds Stepbox.apk with the plain SDK and NDK tools (no Gradle).
# Runs the desktop engine checks first (address, undefined and thread sanitizers).
#
#   ./build.sh          arm64 APK, plus Stepbox.apk.sha256
#   EMU=1 ./build.sh    adds x86_64 for the desktop emulator, writes Stepbox-emu.apk
#
# Signing: STEPBOX_KEYSTORE (default ./stepbox.keystore) and STEPBOX_KEYPASS_FILE, a file
# holding its password on the first line (default ../signing/stepbox.pass). Neither goes in git.
# Your own key, once:
#   keytool -genkeypair -keystore stepbox.keystore -alias stepbox -keyalg RSA -keysize 2048 \
#       -validity 10000 -dname "CN=Stepbox"
# then put the password you chose in the password file (chmod 600).
# An APK signed with another key can't update one signed with this one; uninstall first.
set -eu
cd "$(dirname "$0")"
SDK=${ANDROID_HOME:-$HOME/Android/Sdk}
BT=$SDK/build-tools/${BUILD_TOOLS:-35.0.0}
P=$SDK/platforms/android-36/android.jar
NDK=$SDK/ndk/${NDK_VERSION:-28.2.13676358}/toolchains/llvm/prebuilt/linux-x86_64/bin
KS=${STEPBOX_KEYSTORE:-stepbox.keystore}
PASS=${STEPBOX_KEYPASS_FILE:-../signing/stepbox.pass}
OUTDIR=${STEPBOX_OUT:-../builds}
B=$OUTDIR/apk
NAME=Stepbox.apk

for f in "$P" "$BT/aapt2" "$NDK/clang"; do
    [ -e "$f" ] || { echo "missing $f (set ANDROID_HOME, BUILD_TOOLS or NDK_VERSION)" >&2; exit 1; }
done
if [ ! -f "$KS" ] || [ ! -f "$PASS" ]; then
    echo "No signing key: need $KS and its password file $PASS." >&2
    echo "Make your own with the keytool line at the top of build.sh, or set STEPBOX_KEYSTORE and STEPBOX_KEYPASS_FILE." >&2
    exit 1
fi

mkdir -p "$OUTDIR/test"
CXX=${CXX:-g++}
$CXX -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -o "$OUTDIR/test/test_render" native/engine.cpp native/state.cpp native/test_render.cpp
"$OUTDIR/test/test_render" "$OUTDIR/test/demo.wav"
$CXX -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -o "$OUTDIR/test/test_record" native/engine.cpp native/state.cpp native/recorder.cpp native/songs.cpp \
    native/test_record.cpp -lpthread
"$OUTDIR/test/test_record" "$OUTDIR/test"
$CXX -std=c++17 -O1 -g -Wall -Wextra -fsanitize=thread \
    -o "$OUTDIR/test/test_threads" native/engine.cpp native/state.cpp native/recorder.cpp native/test_threads.cpp -lpthread
"$OUTDIR/test/test_threads" "$OUTDIR/test"

rm -rf "$B"
mkdir -p "$B/classes" "$B/dex"
ABIS="arm64-v8a:aarch64"
if [ -n "${EMU:-}" ]; then ABIS="$ABIS x86_64:x86_64"; NAME=Stepbox-emu.apk; fi
for a in $ABIS; do
    abi=${a%%:*}; cc=${a##*:}
    mkdir -p "$B/lib/$abi"
    "$NDK/$cc-linux-android29-clang++" -std=c++17 -O2 -Wall -fPIC -shared -fno-exceptions -fno-rtti -fvisibility=hidden \
        -static-libstdc++ -Wl,-z,max-page-size=16384 -Wl,--gc-sections -Wl,--no-undefined -Wl,--build-id=none \
        -ffile-prefix-map="$PWD"=. \
        -o "$B/lib/$abi/libstepbox.so" native/engine.cpp native/state.cpp native/recorder.cpp native/songs.cpp native/export.cpp native/jni.cpp \
        -laaudio -lmediandk -llog -lm
    "$NDK/llvm-strip" --strip-unneeded "$B/lib/$abi/libstepbox.so"
done

# BuildFlags.EMU: only the emulator build lets the updater use a local test server (plain HTTP to
# 127.0.0.1). The release build has EMU = false, so javac drops that code entirely.
mkdir -p "$B/gen/dev/sana/stepbox"
EMUFLAG=false
MANIFEST=AndroidManifest.xml
"$BT/aapt2" compile --dir res -o "$B/res.zip"
RES="$B/res.zip"
if [ -n "${EMU:-}" ]; then
    EMUFLAG=true
    mkdir -p "$B/res-emu/xml"
    cat > "$B/res-emu/xml/net_emu.xml" <<'XML'
<?xml version="1.0" encoding="utf-8"?>
<network-security-config>
    <domain-config cleartextTrafficPermitted="true"><domain includeSubdomains="false">127.0.0.1</domain></domain-config>
</network-security-config>
XML
    "$BT/aapt2" compile --dir "$B/res-emu" -o "$B/res-emu.zip"
    RES="$RES $B/res-emu.zip"
    sed 's|<application |<application android:networkSecurityConfig="@xml/net_emu" |' AndroidManifest.xml > "$B/AndroidManifest.xml"
    MANIFEST="$B/AndroidManifest.xml"
fi
printf 'package dev.sana.stepbox;\n\nfinal class BuildFlags {\n    static final boolean EMU = %s;\n    private BuildFlags() {}\n}\n' \
    "$EMUFLAG" > "$B/gen/dev/sana/stepbox/BuildFlags.java"
# shellcheck disable=SC2086
"$BT/aapt2" link -I "$P" --manifest "$MANIFEST" -o "$B/base.apk" $RES --java "$B/gen" --auto-add-overlay
javac -nowarn --release 11 -classpath "$P" -d "$B/classes" src/dev/sana/stepbox/*.java $(find "$B/gen" -name '*.java')
"$BT/d8" --release --min-api 29 --lib "$P" --output "$B/dex" $(find "$B/classes" -name '*.class')
cp "$B/base.apk" "$B/unsigned.apk"
(cd "$B/dex" && zip -q ../unsigned.apk classes.dex)
(cd "$B" && zip -q -0 -r unsigned.apk lib)
"$BT/zipalign" -f -P 16 4 "$B/unsigned.apk" "$B/aligned.apk"
"$BT/apksigner" sign --ks "$KS" --ks-pass "file:$PASS" --v2-signing-enabled true --v3-signing-enabled true \
    --out "$OUTDIR/$NAME" "$B/aligned.apk" 2>/dev/null
rm -f "$OUTDIR/$NAME.idsig"
# --min-sdk-version 24 makes apksigner check the v2 block too, not only v3
"$BT/apksigner" verify --min-sdk-version 24 -v --print-certs "$OUTDIR/$NAME" 2>/dev/null \
    | grep -E '^Verified using v[23] |certificate SHA-256'
if [ -z "${EMU:-}" ]; then (cd "$OUTDIR" && sha256sum "$NAME" > "$NAME.sha256"); fi
echo "built $OUTDIR/$NAME"
