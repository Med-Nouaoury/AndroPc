#!/usr/bin/env bash
# Builds AndroPC's engine parts and puts them where Gradle packs them.
# Needs the Android SDK (ANDROID_HOME) with the NDK and CMake versions below. Runs in Git Bash on Windows.
set -euo pipefail

BOX64_TAG=v0.4.5-2
BOX64_COMMIT=76a690cf67ccdfd45900751873d972954001b12c
NDK_VERSION=27.1.12297006
CMAKE_VERSION=3.22.1

cd "$(dirname "$0")"
ROOT=$(pwd -W 2>/dev/null || pwd)
SDK=${ANDROID_HOME:?set ANDROID_HOME to the Android SDK folder}
SDK=${SDK//\\//}
NDK="$SDK/ndk/$NDK_VERSION"
CMAKE="$SDK/cmake/$CMAKE_VERSION/bin/cmake"
LLVM=$(echo "$NDK"/toolchains/llvm/prebuilt/*/bin)
LIBS="$ROOT/../app/src/main/jniLibs/arm64-v8a"
ASSETS="$ROOT/../app/src/main/assets/engine"
mkdir -p build "$LIBS" "$ASSETS"

if [ ! -d build/box64 ]; then
    git -c advice.detachedHead=false clone --depth 1 --branch "$BOX64_TAG" \
        https://github.com/ptitSeb/box64 build/box64
fi
if [ "$(git -C build/box64 rev-parse HEAD)" != "$BOX64_COMMIT" ]; then
    echo "build/box64 is not at $BOX64_COMMIT" >&2
    exit 1
fi

# CI=ON skips regenerating wrappers that the tag already contains; that command is too long for Windows.
"$CMAKE" -G Ninja -S build/box64 -B build/box64-arm64 \
    -DCMAKE_MAKE_PROGRAM="$SDK/cmake/$CMAKE_VERSION/bin/ninja" \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-28 \
    -DCMAKE_BUILD_TYPE=Release -DANDROID=ON -DARM64=ON -DARM_DYNAREC=ON \
    -DBAD_SIGNAL=ON -DBOX32=OFF -DCI=ON \
    -DCMAKE_EXE_LINKER_FLAGS=-Wl,-z,max-page-size=16384 > build/configure.log
"$CMAKE" --build build/box64-arm64 --target box64 -j "${JOBS:-10}"

# Android only lets an app start programs from its library folder, and only packs files named lib*.so there.
"$LLVM/llvm-strip" -o "$LIBS/libbox64.so" build/box64-arm64/box64
cp build/box64/LICENSE "$ASSETS/box64-LICENSE.txt"

"$LLVM/clang" --target=x86_64-linux-android28 -O2 -Wall -Wextra -Werror -s \
    -Wl,-z,max-page-size=16384 selftest/selftest.c -lm -o "$ASSETS/selftest"

ls -l "$LIBS" "$ASSETS"
