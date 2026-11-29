#!/usr/bin/env python3
"""Auditoria de std::unordered_map / std::unordered_set (determinismo ARM64 ≡ x86-64).

Lookup (find/at/count/contains/operator[]) é seguro. ITERAÇÃO não é: a ordem
depende da biblioteca (libc++ no NDK, libstdc++ no CI) e do histórico de rehash.

O que o script faz:
  1. Descobre variáveis/membros declarados como unordered_* (inclui aliases `using X = ...`).
  2. Procura iteração sobre esses nomes: range-for, .begin()/.cbegin().
  3. Sinaliza chaves de ponteiro (hash depende de endereço/ASLR).
  4. Ignora linhas anotadas com `// det-ok: motivo` (na própria linha ou na anterior).

Limitação assumida: análise textual, não semântica. Nomes repetidos em arquivos
diferentes (ex.: `cache_`) podem gerar falso positivo; anote com det-ok.
Iteração via `auto x = f();` onde f devolve unordered_* não é detectada.

Uso:
  python3 tools/audit_unordered.py core app/src/main/cpp tests
  python3 tools/audit_unordered.py core --report-only      # nunca falha (exit 0)
  python3 tools/audit_unordered.py core --json > audit.json
Saída: exit 1 se houver achados sem det-ok (a menos que --report-only).
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

EXTS = {".cpp", ".cc", ".cxx", ".hpp", ".h", ".hh", ".inl", ".ipp"}
SKIP_DIRS = {"build", ".git", "third_party", "external", "node_modules", ".gradle", "cmake-build-debug"}

UNORD = r"std::unordered_(?:multi)?(?:map|set)"
ALIAS_RE = re.compile(r"\busing\s+(\w+)\s*=\s*" + UNORD)
TYPEDEF_RE = re.compile(r"\btypedef\s+" + UNORD + r"\s*<[^;]*?>\s*(\w+)\s*;")
DECL_RE = re.compile(UNORD + r"\s*<[^;{}()]*?>\s*&?\s*(\w+)\s*[;={(,)]")
PTRKEY_RE = re.compile(UNORD + r"\s*<\s*(?:const\s+)?[\w:]+\s*\*")
DET_OK = "det-ok"


def iter_files(roots):
    for root in roots:
        p = Path(root)
        if p.is_file():
            if p.suffix in EXTS:
                yield p
            continue
        for f in sorted(p.rglob("*")):
            if f.suffix in EXTS and not (set(f.parts) & SKIP_DIRS):
                yield f


def read_lines(path: Path):
    try:
        return path.read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return []


def code_part(line: str) -> str:
    """Remove comentário de linha (mantém o texto antes de //)."""
    i = line.find("//")
    return line if i < 0 else line[:i]


def annotated(lines, idx) -> bool:
    if DET_OK in lines[idx]:
        return True
    return idx > 0 and DET_OK in lines[idx - 1] and lines[idx - 1].lstrip().startswith("//")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("paths", nargs="+")
    ap.add_argument("--report-only", action="store_true")
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args()

    files = list(iter_files(args.paths))
    contents = {f: read_lines(f) for f in files}

    # Passo 1: aliases e nomes declarados (projeto inteiro).
    aliases: set[str] = set()
    for lines in contents.values():
        for ln in lines:
            c = code_part(ln)
            for m in ALIAS_RE.finditer(c):
                aliases.add(m.group(1))
            for m in TYPEDEF_RE.finditer(c):
                aliases.add(m.group(1))
    alias_decl = [re.compile(r"\b" + re.escape(a) + r"\s*&?\s*(\w+)\s*[;={(,)]") for a in sorted(aliases)]

    names: dict[str, list[str]] = {}
    declarations = 0
    ptr_keys = []
    for f, lines in contents.items():
        for i, ln in enumerate(lines):
            c = code_part(ln)
            found = [m.group(1) for m in DECL_RE.finditer(c)]
            for rx in alias_decl:
                found += [m.group(1) for m in rx.finditer(c)]
            for n in found:
                names.setdefault(n, []).append(f"{f}:{i + 1}")
                declarations += 1
            if PTRKEY_RE.search(c) and not annotated(lines, i):
                ptr_keys.append({"file": str(f), "line": i + 1, "kind": "chave-ponteiro", "text": ln.strip()})

    # Passo 2: iteração sobre os nomes encontrados.
    findings = list(ptr_keys)
    suppressed = 0
    for name in sorted(names):
        n = re.escape(name)
        range_for = re.compile(r"\bfor\s*\([^)]*:\s*(?:\*\s*)?(?:[\w\]\[]+(?:\.|->))*" + n + r"\s*\)")
        begin_it = re.compile(r"\b" + n + r"\s*(?:\.|->)\s*c?begin\s*\(")
        for f, lines in contents.items():
            for i, ln in enumerate(lines):
                c = code_part(ln)
                kind = None
                if range_for.search(c):
                    kind = "range-for"
                elif begin_it.search(c):
                    kind = "begin()"
                if not kind:
                    continue
                if annotated(lines, i):
                    suppressed += 1
                    continue
                findings.append({"file": str(f), "line": i + 1, "kind": kind, "name": name, "text": ln.strip()})

    findings.sort(key=lambda d: (d["file"], d["line"], d["kind"]))

    if args.json:
        json.dump({"arquivos": len(files), "declaracoes": declarations, "nomes": sorted(names),
                   "suprimidos": suppressed, "achados": findings}, sys.stdout, ensure_ascii=False, indent=2)
        print()
    else:
        print(f"arquivos: {len(files)}  declarações unordered_*: {declarations}  "
              f"nomes distintos: {len(names)}  anotados (det-ok): {suppressed}")
        for d in findings:
            tag = d.get("name", "")
            print(f"{d['file']}:{d['line']}: [{d['kind']}] {tag}  ->  {d['text']}")
        if findings:
            print(f"\n{len(findings)} achado(s). Troque por det::for_each_sorted / sorted_keys "
                  f"(core/determinism/det_order.hpp) ou anote `// det-ok: motivo`.")
        else:
            print("nenhuma iteração sobre unordered_* sem anotação.")

    return 0 if (args.report_only or not findings) else 1


if __name__ == "__main__":
    sys.exit(main())
