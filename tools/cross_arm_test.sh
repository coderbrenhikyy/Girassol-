#!/usr/bin/env bash
# Projeto Girassol — teste do núcleo C++ em ARM de verdade (emulação qemu-user), linkado estaticamente.
# Uso: tools/cross_arm_test.sh aarch64|armhf [filtro de testes]
# Requer: qemu-user, g++-aarch64-linux-gnu / g++-arm-linux-gnueabihf, third_party/sqlite (tools/fetch_sqlite.sh) e
# um clone de zlib em $ZLIB_DIR (git clone --branch v1.3.1 https://github.com/madler/zlib.git).
# Valida: compilação -Werror em ARM, FMA desligado (-ffp-contract=off), e o mesmo resultado dos testes em ARM64 e ARMv7.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ARCH="${1:?aarch64|armhf}"; FILTER="${2:-}"
ZLIB_DIR="${ZLIB_DIR:-/tmp/zl/zlib}"
case "$ARCH" in
  aarch64) CXX=aarch64-linux-gnu-g++; CC=aarch64-linux-gnu-gcc; QEMU=qemu-aarch64 ;;
  armhf)   CXX=arm-linux-gnueabihf-g++; CC=arm-linux-gnueabihf-gcc; QEMU=qemu-arm ;;
  *) echo "arquitetura desconhecida"; exit 2 ;;
esac
OUT="$ROOT/build-cross-$ARCH"; mkdir -p "$OUT/obj"; cd "$OUT"
# Cabeçalho alterado ⇒ recompila tudo (objetos antigos com outro layout de classe violariam a ODR e travariam em free()).
if [[ -f obj/.stamp ]] && [[ -n "$(find "$ROOT/core/include" "$ROOT/tests" -name '*.hpp' -newer obj/.stamp -print -quit)" ]]; then rm -f obj/*.o; fi
FLAGS=(-std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Wpedantic -Wshadow -I"$ROOT/core/include" -I"$ROOT/core" -I"$ROOT/third_party/sqlite" -I"$ROOT/tests")
# C: sqlite + zlib
for f in "$ROOT/third_party/sqlite/sqlite3.c" "$ZLIB_DIR"/{adler32,crc32,deflate,infback,inffast,inflate,inftrees,trees,zutil,compress,uncompr,gzclose,gzlib,gzread,gzwrite}.c; do
  o="obj/$(basename "$f" .c).o"; [[ "$o" -nt "$f" ]] || "$CC" -O2 -w -DSQLITE_THREADSAFE=1 -DSQLITE_OMIT_LOAD_EXTENSION -I"$ZLIB_DIR" -c "$f" -o "$o" &
done; wait
# C++: núcleo (sem Filament/JNI) e testes
SRC=$(ls "$ROOT"/core/src/*.cpp | grep -v graphics_filament)
TESTS=$(ls "$ROOT"/tests/test_*.cpp | grep -v -E "test_(phase_a_closure|v71_omori_largura|geo_bridge|geo_v8|fenomenos_e_inferencia)\.cpp")
for f in $SRC $TESTS; do
  o="obj/$(basename "$f" .cpp).o"
  [[ "$o" -nt "$f" ]] || "$CXX" "${FLAGS[@]}" -Werror -c "$f" -o "$o" &
  while (( $(jobs -r | wc -l) >= $(nproc) )); do wait -n; done
done; wait
"$CXX" -static -o girassol_tests obj/*.o -Wl,--whole-archive -lpthread -Wl,--no-whole-archive
touch obj/.stamp
echo "linkado: $(file -b girassol_tests | cut -c1-60)"
"$QEMU" ./girassol_tests $FILTER | tail -25
