#!/usr/bin/env bash
# Projeto Girassol v3.1.0 — compila app/src/main/materials/*.mat → app/src/main/assets/materials/*.filamat (matc oficial).
# Uso: MATC=<caminho do matc> tools/compile_materials.sh
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MATC="${MATC:?defina MATC (tools/fetch_native_deps.sh escreve paths.env)}"
# PLATFORM=mobile (APK) | desktop (testes headless no Linux, ex.: Vulkan/lavapipe)
PLATFORM="${PLATFORM:-mobile}"
OUT="${OUT:-$ROOT/app/src/main/assets/materials}"
mkdir -p "$OUT"
for m in "$ROOT"/app/src/main/materials/*.mat; do
  n="$(basename "$m" .mat)"
  "$MATC" -p "$PLATFORM" -a opengl -a vulkan -o "$OUT/$n.filamat" "$m"
  test -s "$OUT/$n.filamat"
  echo "material $n.filamat ($(stat -c %s "$OUT/$n.filamat") bytes)"
done
