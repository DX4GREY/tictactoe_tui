#!/usr/bin/env bash
# ============================================================================
#  android/build_apk.sh — Cross-compile TicTacToe TUI + ViChaos v3 for Android
#  and package it into a signed android.apk with a native PTY terminal host.
#
#  Environment variables (auto-detected if installed in standard paths):
#    ANDROID_HOME / ANDROID_SDK_ROOT   Android SDK root
#    ANDROID_NDK_HOME                  Android NDK root
#    ANDROID_API                       Target/compile API (default: 34)
#    ANDROID_MIN_API                   NDK native min API (default: 24)
#    ANDROID_OPENSSL_PREFIX            Optional prebuilt arm64 OpenSSL prefix
# ============================================================================
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="$ROOT/build/android"
OUT_APK="$ROOT/bin/android.apk"
ROOT_APK="$ROOT/android.apk"

ANDROID_API="${ANDROID_API:-34}"
ANDROID_MIN_API="${ANDROID_MIN_API:-24}"
OPENSSL_VER="${OPENSSL_VER:-3.3.2}"

# ----------------------------------------------------------------------------
# 1. Locate Android SDK & NDK
# ----------------------------------------------------------------------------
SDK="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}"
if [[ -z "$SDK" ]]; then
  for cand in "$HOME/Android/Sdk" "/opt/android-sdk" "/usr/lib/android-sdk"; do
    if [[ -d "$cand" ]]; then SDK="$cand"; break; fi
  done
fi

if [[ -z "$SDK" || ! -d "$SDK" ]]; then
  cat >&2 <<'EOF'
ERROR: Android SDK not found.
Set ANDROID_HOME (e.g. export ANDROID_HOME=$HOME/Android/Sdk) and install:
  sdkmanager "platforms;android-34" "build-tools;34.0.0" "ndk;26.3.11579264"
EOF
  exit 1
fi

NDK="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}"
if [[ -z "$NDK" && -d "$SDK/ndk" ]]; then
  NDK="$(find "$SDK/ndk" -maxdepth 1 -mindepth 1 -type d | sort -V | tail -n 1 || true)"
fi
if [[ -z "$NDK" && -d "$SDK/ndk-bundle" ]]; then
  NDK="$SDK/ndk-bundle"
fi
if [[ -z "$NDK" || ! -d "$NDK" ]]; then
  cat >&2 <<EOF
ERROR: Android NDK not found under $SDK.
Set ANDROID_NDK_HOME or install via:
  sdkmanager "ndk;26.3.11579264"
EOF
  exit 1
fi

BUILD_TOOLS="$(find "$SDK/build-tools" -maxdepth 1 -mindepth 1 -type d 2>/dev/null | sort -V | tail -n 1 || true)"
ANDROID_JAR="$SDK/platforms/android-$ANDROID_API/android.jar"
if [[ ! -f "$ANDROID_JAR" ]]; then
  ANDROID_JAR="$(find "$SDK/platforms" -name android.jar 2>/dev/null | sort -V | tail -n 1 || true)"
fi

if [[ -z "$BUILD_TOOLS" || ! -x "$BUILD_TOOLS/aapt2" || ! -x "$BUILD_TOOLS/d8" ]]; then
  echo "ERROR: Android build-tools (aapt2, d8, zipalign, apksigner) not found in $SDK/build-tools." >&2
  exit 1
fi
if [[ -z "$ANDROID_JAR" || ! -f "$ANDROID_JAR" ]]; then
  echo "ERROR: android.jar not found in $SDK/platforms." >&2
  exit 1
fi

TOOLCHAIN="$NDK/toolchains/llvm/prebuilt/linux-x86_64"
CC_ARM64="$TOOLCHAIN/bin/aarch64-linux-android${ANDROID_MIN_API}-clang"
CXX_ARM64="$TOOLCHAIN/bin/aarch64-linux-android${ANDROID_MIN_API}-clang++"
if [[ ! -x "$CXX_ARM64" ]]; then
  echo "ERROR: NDK compiler not found at $CXX_ARM64" >&2
  exit 1
fi

mkdir -p "$BUILD" "$ROOT/bin"
echo "== Android SDK: $SDK"
echo "== Android NDK: $NDK"
echo "== Build-Tools: $BUILD_TOOLS"
echo "== Platform:    $ANDROID_JAR"

# ----------------------------------------------------------------------------
# 2. Ensure OpenSSL libcrypto.a for arm64-v8a
# ----------------------------------------------------------------------------
OSSL_PREFIX="${ANDROID_OPENSSL_PREFIX:-$BUILD/openssl-arm64}"
if [[ ! -f "$OSSL_PREFIX/lib/libcrypto.a" ]]; then
  echo "== Building OpenSSL $OPENSSL_VER (libcrypto.a) for android-arm64 (cached)..."
  OSSL_SRC="$BUILD/openssl-$OPENSSL_VER"
  OSSL_TAR="$BUILD/openssl-$OPENSSL_VER.tar.gz"
  if [[ ! -d "$OSSL_SRC" ]]; then
    curl -fSL "https://github.com/openssl/openssl/releases/download/openssl-${OPENSSL_VER}/openssl-${OPENSSL_VER}.tar.gz" -o "$OSSL_TAR"
    tar -xzf "$OSSL_TAR" -C "$BUILD"
  fi
  (
    cd "$OSSL_SRC"
    export ANDROID_NDK_ROOT="$NDK"
    export PATH="$TOOLCHAIN/bin:$PATH"
    ./Configure android-arm64 "-D__ANDROID_API__=$ANDROID_MIN_API" \
      no-shared no-tests no-ui-console no-apps \
      --prefix="$OSSL_PREFIX" --openssldir="$OSSL_PREFIX/ssl"
    make -j"$(nproc)" build_libs
    make install_dev
  )
fi

# ----------------------------------------------------------------------------
# 3. Cross-compile native binary (libtictactoe_bin.so) & JNI PTY (libpty_bridge.so)
# ----------------------------------------------------------------------------
echo "== Compiling native arm64-v8a binaries..."
OBJ_DIR="$BUILD/obj-arm64"
LIB_DIR="$BUILD/apk-stage/lib/arm64-v8a"
mkdir -p "$OBJ_DIR/client" "$OBJ_DIR/common" "$OBJ_DIR/vichaos/core" "$OBJ_DIR/vichaos/utils" "$LIB_DIR"

COMMON_INC="-I$ROOT/common -I$ROOT/common/vichaos/include -I$OSSL_PREFIX/include"

for f in \
  common/vichaos/src/vichaos.c \
  common/vichaos/src/core/cipher.c \
  common/vichaos/src/core/kdf.c \
  common/vichaos/src/core/memory.c \
  common/vichaos/src/utils/error.c; do
  rel="${f#common/vichaos/src/}"
  "$CC_ARM64" -std=c11 -O2 -fPIE -Wall $COMMON_INC -c "$ROOT/$f" -o "$OBJ_DIR/vichaos/${rel%.c}.o"
done

"$CXX_ARM64" -std=c++17 -O2 -fPIE -Wall -Wextra $COMMON_INC \
  -c "$ROOT/common/crypto.cpp" -o "$OBJ_DIR/common/crypto.o"

CLIENT_OBJS=()
for f in "$ROOT"/client/src/*.cpp; do
  base="$(basename "$f" .cpp)"
  out="$OBJ_DIR/client/$base.o"
  "$CXX_ARM64" -std=c++17 -O2 -fPIE -Wall -Wextra $COMMON_INC -I"$ROOT/client/src" \
    -c "$f" -o "$out"
  CLIENT_OBJS+=("$out")
done

# Packaged as libtictactoe_bin.so (PIE executable) so Android 10+ allows execv()
# from ApplicationInfo.nativeLibraryDir under W^X SELinux policy.
"$CXX_ARM64" -fPIE -pie \
  "${CLIENT_OBJS[@]}" \
  "$OBJ_DIR/common/crypto.o" \
  "$OBJ_DIR/vichaos/vichaos.o" \
  "$OBJ_DIR/vichaos/core/cipher.o" \
  "$OBJ_DIR/vichaos/core/kdf.o" \
  "$OBJ_DIR/vichaos/core/memory.o" \
  "$OBJ_DIR/vichaos/utils/error.o" \
  "$OSSL_PREFIX/lib/libcrypto.a" \
  -static-libstdc++ -ldl -lm \
  -o "$LIB_DIR/libtictactoe_bin.so"

"$CC_ARM64" -std=c11 -O2 -fPIC -shared -Wall -Wextra \
  "$ROOT/android/jni/pty_bridge.c" \
  -o "$LIB_DIR/libpty_bridge.so"

# ----------------------------------------------------------------------------
# 4. Compile Android resources & Java terminal host
# ----------------------------------------------------------------------------
echo "== Compiling Android resources & Java sources..."
RES_FLAT="$BUILD/res.zip"
GEN_DIR="$BUILD/gen"
CLS_DIR="$BUILD/classes"
DEX_DIR="$BUILD/dex"
rm -rf "$GEN_DIR" "$CLS_DIR" "$DEX_DIR"
mkdir -p "$GEN_DIR" "$CLS_DIR" "$DEX_DIR"

"$BUILD_TOOLS/aapt2" compile --dir "$ROOT/android/res" -o "$RES_FLAT"
"$BUILD_TOOLS/aapt2" link \
  -o "$BUILD/unaligned.apk" \
  -I "$ANDROID_JAR" \
  --manifest "$ROOT/android/AndroidManifest.xml" \
  --java "$GEN_DIR" \
  "$RES_FLAT"

JAVA_SRCS=()
while IFS= read -r jf; do JAVA_SRCS+=("$jf"); done < <(find "$ROOT/android/java" "$GEN_DIR" -name '*.java')

javac -source 8 -target 8 -classpath "$ANDROID_JAR" -Xlint:-options -d "$CLS_DIR" "${JAVA_SRCS[@]}"

CLASS_FILES=()
while IFS= read -r cf; do CLASS_FILES+=("$cf"); done < <(find "$CLS_DIR" -name '*.class')
"$BUILD_TOOLS/d8" --min-api "$ANDROID_MIN_API" --lib "$ANDROID_JAR" --output "$DEX_DIR" "${CLASS_FILES[@]}"

# ----------------------------------------------------------------------------
# 5. Package, align, and sign android.apk
# ----------------------------------------------------------------------------
echo "== Packaging & signing android.apk..."
cp "$DEX_DIR/classes.dex" "$BUILD/apk-stage/classes.dex"
(
  cd "$BUILD/apk-stage"
  zip -qr "$BUILD/unaligned.apk" classes.dex lib/
)

"$BUILD_TOOLS/zipalign" -f -p 4 "$BUILD/unaligned.apk" "$BUILD/aligned.apk"

KEYSTORE="$BUILD/debug.keystore"
if [[ ! -f "$KEYSTORE" ]]; then
  keytool -genkeypair -v -keystore "$KEYSTORE" \
    -storepass android -alias androiddebugkey -keypass android \
    -keyalg RSA -keysize 2048 -validity 10000 \
    -dname "CN=TicTacToe TUI Debug,O=TicTacToe,C=US" >/dev/null 2>&1
fi

"$BUILD_TOOLS/apksigner" sign \
  --ks "$KEYSTORE" \
  --ks-key-alias androiddebugkey \
  --ks-pass pass:android \
  --key-pass pass:android \
  --out "$OUT_APK" \
  "$BUILD/aligned.apk"

cp -f "$OUT_APK" "$ROOT_APK"
echo "  [android] -> $OUT_APK (copied to $ROOT_APK)"
ls -lh "$OUT_APK"
