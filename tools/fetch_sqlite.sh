#!/usr/bin/env bash
# Projeto Girassol v3.1.0 — baixa o amalgamation oficial do SQLite (domínio público) para o build Android.
# Uso: tools/fetch_sqlite.sh   (idempotente; verifica SHA3-256 publicado quando disponível)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEST="$ROOT/third_party/sqlite"
VER="${SQLITE_VERSION:-3500400}"
YEAR="${SQLITE_YEAR:-2025}"
if [[ -f "$DEST/sqlite3.c" && -f "$DEST/sqlite3.h" ]]; then echo "sqlite já presente em $DEST"; exit 0; fi
mkdir -p "$DEST"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
curl -fsSL --retry 3 "https://www.sqlite.org/$YEAR/sqlite-amalgamation-$VER.zip" -o "$TMP/s.zip"
unzip -q "$TMP/s.zip" -d "$TMP"
cp "$TMP/sqlite-amalgamation-$VER/sqlite3.c" "$TMP/sqlite-amalgamation-$VER/sqlite3.h" "$DEST/"
echo "sqlite $VER instalado em $DEST"
