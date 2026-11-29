#!/usr/bin/env python3
"""Extrai os arquivos de código do GIRASSOL_UNIFICADO_3.md e confere com o índice SHA-256 (Parte 11).

Uso:  python3 unpack_master_md.py GIRASSOL_UNIFICADO_3.md  pasta_de_saida
v7: blocos entre "# Anexo F — AETHER-WORLD" e "# Parte 24" (Anexo F, Partes 22/23) são gravados em aether/<caminho>,
sem colidir com a árvore do Girassol (E24). O AETHER completo (cabeçalhos incluídos) vem de materialize_repo.py.
Regra: cada arquivo é um título "### `caminho`" seguido de um bloco cercado (``` ou mais crases).
Os blocos da Parte 10 e das Partes 12/13 são extraídos; se um caminho aparece mais de uma vez,
vale o último (as Partes 12/13 trazem as versões mais novas).
"""
import hashlib, os, re, sys

def main(src, out):
    text = open(src, encoding="utf-8").read()
    lines = text.split("\n")
    fim_aether = next((k for k, l in enumerate(lines) if l.startswith("# Parte 24")), len(lines))
    marca = next((k for k, l in enumerate(lines) if l.startswith("# Anexo F — AETHER-WORLD")), len(lines))
    files, order = {}, []
    i = 0
    while i < len(lines):
        m = re.match(r"^### `([^`]+)`\s*$", lines[i])
        if m:
            j = i + 1
            while j < len(lines) and not re.match(r"^`{3,}", lines[j]):
                if lines[j].startswith("#"):  # título seguinte antes de qualquer bloco
                    break
                j += 1
            if j < len(lines) and re.match(r"^`{3,}", lines[j]):
                fence = re.match(r"^(`+)", lines[j]).group(1)
                k = j + 1
                while k < len(lines) and lines[k] != fence:
                    k += 1
                path = m.group(1)
                if marca <= i < fim_aether:
                    path = "aether/" + path
                if ".." in path.split("/") or path.startswith("/"):
                    print("IGNORADO (caminho inseguro):", path); i = k; continue
                if path not in files: order.append(path)
                files[path] = "\n".join(lines[j + 1:k]) + "\n"
                i = k
        i += 1
    # índice da Parte 11: | `arquivo` | linhas | `sha16…` |
    idx = {}
    for m in re.finditer(r"^\| `([^`]+)` \| (\d+) \| `([0-9a-f]{16})…` \|$", text, re.M):
        idx[m.group(1)] = (int(m.group(2)), m.group(3))
    # o gerador original não deixava "\n" final em alguns arquivos: se o índice só confere sem ele, remove
    for p in order:
        if p in idx:
            h = idx[p][1]
            if not hashlib.sha256(files[p].encode("utf-8")).hexdigest().startswith(h) and \
               hashlib.sha256(files[p].rstrip("\n").encode("utf-8")).hexdigest().startswith(h):
                files[p] = files[p].rstrip("\n")
    for p in order:
        dest = os.path.join(out, p)
        os.makedirs(os.path.dirname(dest) or out, exist_ok=True)
        with open(dest, "w", encoding="utf-8", newline="\n") as fh:
            fh.write(files[p])
    ok = bad = 0; missing = []; mism = []
    for p, (n, h) in sorted(idx.items()):
        if p not in files: missing.append(p); continue
        d = hashlib.sha256(files[p].encode("utf-8")).hexdigest()
        if d.startswith(h): ok += 1
        else: mism.append(p); bad += 1
    print(f"{len(order)} arquivos extraídos para {out}")
    print(f"índice Parte 11: {len(idx)} entradas | conferem: {ok} | divergem: {bad} | sem conteúdo no documento: {len(missing)}")
    for p in mism: print("  DIVERGE:", p)
    for p in missing: print("  SEM CONTEÚDO:", p)
    extra = [p for p in order if p not in idx]
    print(f"extras fora do índice (Partes 12/13): {len(extra)}")
    for p in extra: print("  +", p)
    return 0 if not mism else 1

if __name__ == "__main__":
    if len(sys.argv) != 3: sys.exit(__doc__)
    sys.exit(main(sys.argv[1], sys.argv[2]))
