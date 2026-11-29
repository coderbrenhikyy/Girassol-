#!/usr/bin/env python3
"""Materializador v7 do AETHER-WORLD a partir do monolito .md.

Extrai os blocos "FILE:" (Anexo F + Parte 23); em caminho repetido vale o ÚLTIMO bloco (a Parte 23 substitui o Anexo F).
Compila com CMake se existir; senão usa g++ direto (fallback); roda os testes C++ e Python.
Não aborta se git/cmake estiverem ausentes (E22). Uso: python3 materialize_repo.py <arquivo.md> [destino]
"""
import os, re, shutil, subprocess, sys

PAT = re.compile(r"^(`{3,})[A-Za-z0-9_+-]*\n(?://|#|<!--)\s*FILE:\s*(\S+?)\s*(?:-->)?\n(.*?)\n\1[ \t]*$", re.S | re.M)


def extrair(md: str, dest: str) -> int:
    texto = open(md, encoding="utf-8").read()
    arqs = {}
    for _, rel, corpo in PAT.findall(texto):
        if rel.startswith("/") or ".." in rel.split("/"):
            continue
        arqs[rel] = corpo
    if not arqs:
        raise SystemExit("Nenhum bloco FILE encontrado.")
    for rel, corpo in arqs.items():
        p = os.path.join(dest, rel)
        os.makedirs(os.path.dirname(p) or dest, exist_ok=True)
        with open(p, "w", encoding="utf-8", newline="\n") as f:
            f.write(corpo + "\n")
    print(f"arquivos únicos materializados: {len(arqs)}")
    return len(arqs)


def run(cmd, cwd, env=None):
    print(">>>", " ".join(cmd), flush=True)
    subprocess.run(cmd, cwd=cwd, check=True, env=env)


def main(md: str, dest: str) -> int:
    os.makedirs(dest, exist_ok=True)
    extrair(md, dest)
    if shutil.which("git") and not os.path.isdir(os.path.join(dest, ".git")):
        run(["git", "init", "-q"], dest)
    if shutil.which("cmake") and shutil.which("ctest"):
        run(["cmake", "-S", ".", "-B", "build", "-DCMAKE_BUILD_TYPE=Release"], dest)
        run(["cmake", "--build", "build", "-j"], dest)
        run(["ctest", "--test-dir", "build", "--output-on-failure"], dest)
    elif shutil.which("g++"):
        print("cmake ausente: usando g++ direto")
        fontes = [os.path.join("src", s) for s in ("phenomena.cpp", "active_inference.cpp", "world.cpp")
                  if os.path.exists(os.path.join(dest, "src", s))]
        run(["g++", "-std=c++20", "-O2", "-ffp-contract=off", "-Wall", "-Wextra", "-Iinclude",
             *fontes, os.path.join("tests", "test_suite.cpp"), "-o", "aether_tests"], dest)
        run(["./aether_tests"], dest)
    else:
        print("nem cmake nem g++ disponíveis: testes C++ ignorados")
    env = dict(os.environ, PYTHONPATH=dest + os.pathsep + os.environ.get("PYTHONPATH", ""))
    run([sys.executable, "-m", "unittest", "discover", "-s", "aether_ai", "-t", "."], dest, env)
    print("OK: repositório materializado e testado")
    return 0


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit("Uso: python3 materialize_repo.py <arquivo.md> [destino]")
    sys.exit(main(os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else "aether-world")))
