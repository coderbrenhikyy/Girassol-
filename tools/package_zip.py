#!/usr/bin/env python3
"""Projeto Girassol v3.1.0 — empacota o repositório completo em .zip determinístico.

Exclui diretórios de build, .git, caches do Gradle e a amalgamação do SQLite (baixada por
tools/fetch_sqlite.sh). Inclui o documento único se existir em dist/.
Uso: python3 tools/package_zip.py --out dist/Girassol-3.1.0-completo.zip
"""
from __future__ import annotations

import argparse
import os
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SKIP_DIRS = {".git", ".gradle", ".idea", "__pycache__", ".cxx", ".kotlin", "dist"}
SKIP_FILES = {"sqlite3.c", "sqlite3.h", "sqlite3ext.h", "local.properties"}
FIXED_TIME = (2026, 1, 1, 0, 0, 0)


def skip_dir(rel: Path) -> bool:
    name = rel.name
    if name in SKIP_DIRS or name.startswith("build"):
        return True
    if rel.parts[:2] == ("third_party", "native") or rel.parts[:4] == ("app", "src", "main", "assets"):
        return True   # dependências baixadas e materiais gerados no CI (não versionados)
    return rel.parts[:2] == ("app", "build")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="dist/Girassol-3.1.0-completo.zip")
    ap.add_argument("--include-md", default="dist/GIRASSOL_V3_1_0_COMPLETO.md")
    a = ap.parse_args()
    dst = Path(a.out)
    if not dst.is_absolute():
        dst = ROOT / dst
    dst.parent.mkdir(parents=True, exist_ok=True)
    files: list[Path] = []
    for dp, dns, fns in os.walk(ROOT):
        rd = Path(dp).relative_to(ROOT)
        dns[:] = sorted(d for d in dns if not skip_dir(rd / d))
        files += [rd / f for f in sorted(fns) if f not in SKIP_FILES]
    files.sort(key=lambda p: p.as_posix())
    with zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for f in files:
            info = zipfile.ZipInfo("girassol/" + f.as_posix(), FIXED_TIME)
            mode = 0o755 if f.suffix in {".sh", ".py"} or f.name == "gradlew" else 0o644
            info.external_attr = (0o100000 | mode) << 16
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, (ROOT / f).read_bytes())
        md = Path(a.include_md)
        if not md.is_absolute():
            md = ROOT / md
        if md.exists():
            info = zipfile.ZipInfo("girassol/" + md.name, FIXED_TIME)
            info.external_attr = (0o100644) << 16
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, md.read_bytes())
    print(f"{dst} ({dst.stat().st_size} bytes, {len(files)} arquivos)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
