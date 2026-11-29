#!/usr/bin/env bash
# Projeto Girassol v3.1.0 — dependências nativas reais (fechamento do Lote 3, pendência A).
#   llama.cpp  : código-fonte fixado em LLAMA_TAG, compilado via add_subdirectory (GIRASSOL_WITH_LLAMA=ON)
#   Filament   : binários oficiais fixados em FILAMENT_VERSION
#                - linux         → lib/x86_64 + bin/matc (CI host: backend NOOP headless e compilação dos .mat)
#                - android-native → lib/arm64-v8a (APK)
# Uso: tools/fetch_native_deps.sh [destino]   (idempotente; o CI faz cache do destino com actions/cache)
# Nenhum modelo .gguf é baixado aqui: o modelo é sempre externo ao APK.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEST="${1:-$ROOT/third_party/native}"
LLAMA_TAG="${LLAMA_TAG:-b12830}"
FILAMENT_VERSION="${FILAMENT_VERSION:-v1.81.0}"
mkdir -p "$DEST"

if [[ ! -f "$DEST/llama.cpp/include/llama.h" ]]; then
  rm -rf "$DEST/llama.cpp"
  git clone --depth 1 --branch "$LLAMA_TAG" https://github.com/ggml-org/llama.cpp.git "$DEST/llama.cpp"
  rm -rf "$DEST/llama.cpp/.git"
fi
echo "llama.cpp $LLAMA_TAG em $DEST/llama.cpp"

fetch_filament() {   # $1 = linux | android-native
  local flavor="$1" out="$DEST/filament-$1"
  if [[ -f "$out/filament/include/filament/Engine.h" ]]; then echo "filament-$flavor já presente"; return; fi
  rm -rf "$out"; mkdir -p "$out"
  local url="https://github.com/google/filament/releases/download/$FILAMENT_VERSION/filament-$FILAMENT_VERSION-$flavor.tgz"
  curl -fsSL --retry 3 "$url" -o "$out/f.tgz"
  tar -xzf "$out/f.tgz" -C "$out"
  rm -f "$out/f.tgz"
  # o tgz android-native traz a raiz "filament/"; o linux também — normaliza se vier sem prefixo
  if [[ ! -d "$out/filament" ]]; then mkdir "$out/filament.tmp"; mv "$out"/* "$out/filament.tmp/" 2>/dev/null || true; mv "$out/filament.tmp" "$out/filament"; fi
  test -f "$out/filament/include/filament/Engine.h"
  echo "filament $FILAMENT_VERSION ($flavor) em $out/filament"
}
fetch_filament linux
fetch_filament android-native
test -f "$DEST/filament-android-native/filament/lib/arm64-v8a/libfilament.a"
test -x "$DEST/filament-linux/filament/bin/matc"

cat > "$DEST/paths.env" <<ENV
LLAMA_CPP_DIR=$DEST/llama.cpp
FILAMENT_HOST_DIR=$DEST/filament-linux/filament
FILAMENT_ANDROID_DIR=$DEST/filament-android-native/filament
MATC=$DEST/filament-linux/filament/bin/matc
ENV
cat "$DEST/paths.env"
