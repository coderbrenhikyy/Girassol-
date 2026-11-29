#!/usr/bin/env python3
"""Projeto Girassol v3.1.0 — gera o documento ÚNICO e completo (.md) com:
árvore de arquivos, documentação científica de todos os lotes (equações, teoremas, provas, referências),
TODO o código-fonte (C++20, JNI, Kotlin/Compose, Gradle, CMake, CI), testes e guia do próximo lote.

Uso: python3 tools/build_master_md.py --out dist/GIRASSOL_V3_1_0_COMPLETO.md
Determinístico: a ordem dos arquivos é fixa (lexicográfica dentro de cada seção).
"""
from __future__ import annotations

import argparse
import hashlib
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

EXCLUDE_DIRS = {".git", ".gradle", ".idea", "dist", "__pycache__", ".cxx", ".kotlin"}
EXCLUDE_PREFIXES = ("build",)            # build/, build-rel/, build-clang/ ...
EXCLUDE_FILES = {"sqlite3.c", "sqlite3.h", "sqlite3ext.h", "local.properties"}
TEXT_EXT = {
    ".cpp": "cpp", ".hpp": "cpp", ".h": "cpp", ".c": "c", ".kt": "kotlin", ".kts": "kotlin",
    ".java": "java", ".py": "python", ".sh": "bash", ".yml": "yaml", ".yaml": "yaml", ".xml": "xml",
    ".json": "json", ".txt": "cmake", ".cmake": "cmake", ".properties": "properties", ".md": "markdown",
    ".pro": "text", ".gitignore": "text",
}

# Seções na ordem de leitura recomendada.
SECTIONS = [
    ("Build raiz e configuração", lambda p: p.parts[0] in {"CMakeLists.txt", "settings.gradle.kts", "build.gradle.kts",
                                                                  "gradle.properties", ".gitignore"}),
    ("Núcleo C++20 — cabeçalhos", lambda p: p.parts[:3] == ("core", "include", "girassol") or p.parts[:2] == ("core", "girassol_core.cmake")),
    ("Núcleo C++20 — implementação", lambda p: p.parts[:2] == ("core", "src")),
    ("Ponte JNI blindada", lambda p: p.parts[:2] == ("core", "jni")),
    ("Testes C++20 (ASan/UBSan)", lambda p: p.parts[0] == "tests"),
    ("Teste de host JVM da ponte JNI", lambda p: p.parts[0] == "hosttest"),
    ("Android — Kotlin + Jetpack Compose", lambda p: p.parts[0] == "app"),
    ("Dependências de terceiros (scripts, sem binários)", lambda p: p.parts[0] == "third_party"),
    ("Ferramentas", lambda p: p.parts[0] == "tools"),
    ("CI — GitHub Actions", lambda p: p.parts[0] == ".github"),
]


def excluded(rel: Path) -> bool:
    for part in rel.parts[:-1]:
        if part in EXCLUDE_DIRS or part.startswith(EXCLUDE_PREFIXES):
            return True
    if rel.parts and (rel.parts[0] in EXCLUDE_DIRS or rel.parts[0].startswith(EXCLUDE_PREFIXES)):
        return True
    if rel.name in EXCLUDE_FILES:
        return True
    if len(rel.parts) >= 2 and rel.parts[0] == "app" and rel.parts[1] == "build":
        return True
    if rel.parts[:2] == ("third_party", "native") or rel.parts[:4] == ("app", "src", "main", "assets"):
        return True   # dependências baixadas e materiais gerados no CI (não versionados)
    return False


def all_files() -> list[Path]:
    out = []
    for dirpath, dirnames, filenames in os.walk(ROOT):
        rd = Path(dirpath).relative_to(ROOT)
        dirnames[:] = sorted(d for d in dirnames if not excluded(rd / d / "x"))
        for f in sorted(filenames):
            rel = rd / f
            if not excluded(rel):
                out.append(rel)
    return sorted(out, key=lambda p: p.as_posix())


def lang_of(p: Path) -> str:
    if p.name == ".gitignore":
        return "text"
    if p.name == "CMakeLists.txt":
        return "cmake"
    return TEXT_EXT.get(p.suffix, "text")


def is_text(p: Path) -> bool:
    try:
        (ROOT / p).read_text(encoding="utf-8")
        return True
    except (UnicodeDecodeError, OSError):
        return False


def tree(files: list[Path]) -> str:
    lines = ["girassol/"]
    seen = set()
    for f in files:
        for i in range(1, len(f.parts)):
            d = Path(*f.parts[:i])
            if d not in seen:
                seen.add(d)
                lines.append("    " * i + d.name + "/")
        lines.append("    " * len(f.parts) + f.name)
    return "\n".join(lines)


def fence(text: str) -> str:
    """Escolhe uma cerca maior que qualquer sequência de crases do conteúdo."""
    n, run = 3, 0
    for ch in text:
        run = run + 1 if ch == "`" else 0
        n = max(n, run + 1)
    return "`" * n


# Documentos por lote, na ordem de leitura (cumulativos: o documento do lote N inclui os lotes 1..N).
LOTE_DOCS = [
    (1, "Documentação científica do Lote 1 (clima, eventos extremos, ecologia, patógenos, voz, memória)", "docs/DOCS_TEOREMAS_E_CIENCIA.md"),
    (1, "Lote 1 consolidado: arquitetura, build, testes", "docs/LOTE_1_CONSOLIDADO.md"),
    (2, "Lote 2: modelos, cálculos, teoremas e referências", "docs/DOCS_LOTE_2_TEOREMAS.md"),
    (2, "Lote 2 consolidado e guia de transição para o Lote 3", "docs/LOTE_2_CONSOLIDADO.md"),
    (3, "Lote 3: Omega V1–V10, ciência da aba Mundo, cognição MB-v1.0 e gráficos adaptativos", "docs/DOCS_LOTE3_OMEGA_E_COGNICAO.md"),
    (3, "Fechamento do Lote 3: Filament e llama.cpp reais, Thermal HAL, L9 completo e portão sequencial T20-S", "docs/DOCS_LOTE3_FECHAMENTO.md"),
    (3, "Lote 3 consolidado e guia de transição para o Lote 4", "docs/LOTE_3_CONSOLIDADO.md"),
]


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="dist/GIRASSOL_V3_1_0_COMPLETO.md")
    ap.add_argument("--lote", type=int, default=0, help="0 = o maior lote cujos documentos existem")
    args = ap.parse_args()

    lote = args.lote or max(n for n, _, d in LOTE_DOCS if (ROOT / d).exists())
    docs_sel = [(t, Path(d)) for n, t, d in LOTE_DOCS if n <= lote]
    for _, d in docs_sel:
        if not (ROOT / d).exists():
            print(f"faltando {d}", file=sys.stderr)
            return 1
    files = [f for f in all_files() if is_text(f)]
    code_files = [f for f in files if f.parts[0] != "docs" and f.name != "README.md"]

    out: list[str] = []
    out.append(f"# Projeto Girassol v3.1.0 — Lote {lote} completo (documento único)\n")
    out.append("Documento gerado automaticamente por `tools/build_master_md.py` a partir do repositório. "
               "Contém a arquitetura, todas as equações, teoremas e lemas com demonstrações, as referências "
               f"científicas dos Lotes 1 a {lote}, **todo o código-fonte** (sem omissões), os testes, o pipeline de CI "
               f"e o guia de transição para o Lote {lote + 1}.\n")
    out.append("## Sumário\n")
    toc = ["README"] + [t for t, _ in docs_sel] + ["Árvore completa de arquivos", "Código-fonte completo, por seção", "Índice de integridade (SHA-256)"]
    out.append("".join(f"{i}. {t}\n" for i, t in enumerate(toc, 1)))

    part = 1
    out.append(f"\n---\n\n# Parte {part} — README\n")
    out.append(demote((ROOT / "README.md").read_text(encoding="utf-8")))
    for t, d in docs_sel:
        part += 1
        out.append(f"\n---\n\n# Parte {part} — {t}\n")
        out.append(demote((ROOT / d).read_text(encoding="utf-8")))

    part += 1
    out.append(f"\n---\n\n# Parte {part} — Árvore completa de arquivos\n")
    out.append("```text\n" + tree(files) + "\n```\n")

    part += 1
    out.append(f"\n---\n\n# Parte {part} — Código-fonte completo\n")
    placed: set[Path] = set()
    total_lines = 0
    for title, pred in SECTIONS:
        sel = [f for f in code_files if f not in placed and pred(f)]
        if not sel:
            continue
        out.append(f"\n## {title}\n")
        for f in sel:
            placed.add(f)
            txt = (ROOT / f).read_text(encoding="utf-8")
            total_lines += txt.count("\n") + 1
            fz = fence(txt)
            out.append(f"\n### `{f.as_posix()}`\n\n{fz}{lang_of(f)}\n{txt.rstrip()}\n{fz}\n")
    rest = [f for f in code_files if f not in placed]
    if rest:
        out.append("\n## Outros arquivos\n")
        for f in rest:
            txt = (ROOT / f).read_text(encoding="utf-8")
            total_lines += txt.count("\n") + 1
            fz = fence(txt)
            out.append(f"\n### `{f.as_posix()}`\n\n{fz}{lang_of(f)}\n{txt.rstrip()}\n{fz}\n")

    part += 1
    out.append(f"\n---\n\n# Parte {part} — Índice de integridade (SHA-256)\n\n| Arquivo | Linhas | SHA-256 |\n|---|---:|---|\n")
    for f in files:
        b = (ROOT / f).read_bytes()
        nl = b.count(b"\n") + 1
        out.append(f"| `{f.as_posix()}` | {nl} | `{hashlib.sha256(b).hexdigest()[:16]}…` |\n")
    out.append(f"\nTotal: {len(files)} arquivos de texto; {total_lines} linhas de código incluídas na parte de código-fonte.\n")

    dst = Path(args.out)
    if not dst.is_absolute():
        dst = ROOT / dst
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_text("".join(out), encoding="utf-8")
    print(f"{dst} ({dst.stat().st_size} bytes, {len(files)} arquivos)")
    return 0


def demote(md: str) -> str:
    """Rebaixa cabeçalhos em um nível (# -> ##) fora de blocos de código, para aninhar no documento."""
    res, in_code, fz = [], False, ""
    for line in md.splitlines():
        s = line.lstrip()
        if s.startswith("```"):
            ticks = len(s) - len(s.lstrip("`"))
            if not in_code:
                in_code, fz = True, "`" * ticks
            elif s.startswith(fz) and s.strip("`").strip() == "":
                in_code = False
        if not in_code and line.startswith("#"):
            line = "#" + line
        res.append(line)
    return "\n".join(res) + "\n"


if __name__ == "__main__":
    sys.exit(main())
