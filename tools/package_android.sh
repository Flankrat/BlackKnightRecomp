#!/bin/bash
# The Android app: builds the core library (librecomparch.so, arm64-v8a) with the NDK, puts it
# in the app (android/app/src/main/jniLibs/arm64-v8a/) and builds the APK with Gradle, into
# dist/publish-android/RecompArch-<version>-android-arm64.apk. No game code and no game data are
# in it: the player installs their own disc in the app.
#
# For now the APK is signed with the Android SDK's debug key (installable by hand, not on a
# store), and a game's code is built on a PC and imported in the app (MainActivity "Import game
# code") until the app carries its own build kit.
#
# Usage:
#   tools/package_android.sh [-v version] [-n nod dir] [-k keystore] [-o out dir] [-s]
#     -v  version string (default: $BKR_VERSION, else git describe)
#     -n  libnod built for Android arm64 (its install folder, with lib/cmake/nod): the disc
#         installer (default $RECOMP_NOD_ANDROID; without it the app can't install games)
#     -k  the key to sign with (a debug-style keystore, password "android"), the same on every
#         machine so a newer APK installs over the old one (default $RECOMP_KEYSTORE; without
#         it the SDK's debug key of this machine)
#     -o  where the APK goes (default dist/publish-android)
#     -s  skip building the core (use build/android as it is)
#   tools/package_android.sh -h      this text
# Needs: ANDROID_HOME (or ~/android-sdk) with the NDK, platform android-36 and build-tools; a JDK
# 17+; cmake and ninja. Gradle comes from the wrapper (android/gradlew).
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
version="${BKR_VERSION:-}" nod="${RECOMP_NOD_ANDROID:-}" key="${RECOMP_KEYSTORE:-}" outdir=$root/dist/publish-android skipBuild=0
while getopts "v:n:k:o:sh" o; do
    case $o in
        v) version=$OPTARG ;;
        n) nod=$OPTARG ;;
        k) key=$OPTARG ;;
        o) outdir=$OPTARG ;;
        s) skipBuild=1 ;;
        *) sed -n '2,23p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    esac
done
[ -n "$version" ] || version=$(git -C "$root" describe --tags --always 2>/dev/null | sed 's/^v//' || echo dev)
sdk=${ANDROID_HOME:-$HOME/android-sdk}
ndk=$(ls -d "$sdk"/ndk/* | sort -V | tail -1)
[ -d "$ndk" ] || { echo "No NDK in $sdk/ndk" >&2; exit 1; }
[ -n "$nod" ] || echo "Warning: no -n (libnod for Android): the app won't be able to install games" >&2

# 1. the core library
build=$root/build/android
if [ $skipBuild = 0 ]; then
    cmake -S "$root" -B "$build" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-33 -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=RelWithDebInfo \
        -DRECOMP_OUT_DIR="$build/out" -DRECOMP_NOD_ANDROID="$nod"
    BKR_VERSION="$version" cmake --build "$build" --target RecompArch
fi

# 2. into the app, without its debug info (stripped here, so Gradle needn't find the NDK)
libs=$root/android/app/src/main/jniLibs/arm64-v8a
mkdir -p "$libs"
"$ndk"/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip --strip-debug -o "$libs/librecomparch.so" "$build/out/librecomparch.so"

# 3. the APK
export ANDROID_HOME=$sdk
(cd "$root/android" && ./gradlew --no-daemon -q assembleRelease -PrecompVersion="$version" ${key:+-PrecompKeystore="$key"})
mkdir -p "$outdir"
apk=$outdir/RecompArch-$version-android-arm64.apk
cp "$root/android/app/build/outputs/apk/release/app-release.apk" "$apk"
ls -la "$apk"
