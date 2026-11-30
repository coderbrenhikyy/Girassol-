#!/usr/bin/env python3
"""Valida o render REAL do mundo continental (tools/render_capture --continental): vegetação instanciada com galhos e
folhas, grama, água com absorção (turquesa no raso), tromba d'água visível como coluna escura, olho do furacão com céu azul,
detritos dos vórtices. Uso: check_continental.py <prefixo>"""
import json, sys

def load(p):
    with open(p, "rb") as f:
        assert f.readline().strip() == b"P6"
        w, h = map(int, f.readline().split()); f.readline()
        return w, h, f.read()

def px(d, w, x, y):
    i = (y * w + x) * 3
    return d[i], d[i + 1], d[i + 2]

def main(prefix):
    ok = True
    def chk(c, msg):
        nonlocal ok
        print(("OK   " if c else "FALHA"), msg); ok = ok and c
    st = {n: json.load(open(f"{prefix}_{n}.json")) for n in ["prado", "baia", "tornado", "tromba", "furacao", "lago_cima", "lago", "cordilheira", "relampago", "noite", "lua"]}
    # (c) árvores com galhos e folhas instanciadas + grama
    p = st["prado"]
    chk(p["trees"] > 5 and p["leafCards"] > 1000 and p["leaves"] > 7 * p["leafCards"] * 0.99, f"prado: {p['trees']} árvores, {p['leafCards']} raminhos, {p['leaves']} folhas individuais")
    chk(p["grass"] > 5000, f"prado: {p['grass']} lâminas de grama instanciadas")
    w, h, d = load(f"{prefix}_prado.ppm")
    green = sum(1 for y in range(h // 2, h, 3) for x in range(0, w, 3) if (lambda c: c[1] > c[0] * 1.1 and c[1] > c[2] * 1.1)(px(d, w, x, y)))
    chk(green / ((h // 2 // 3) * (w // 3)) > 0.35, f"prado: metade inferior é vegetação verde ({100 * green / ((h // 2 // 3) * (w // 3)):.0f}%)")
    # (c) água Beer–Lambert: baía rasa turquesa (G e B ≫ R); lago profundo visto de cima: azul domina
    w, h, d = load(f"{prefix}_baia.ppm")
    r = g = b = n = 0
    for y in range(h // 2, h, 4):
        for x in range(0, w, 4):
            c = px(d, w, x, y); r += c[0]; g += c[1]; b += c[2]; n += 1
    chk(g / n > 1.6 * r / n and b / n > 1.6 * r / n, f"baía rasa turquesa (R {r // n}, G {g // n}, B {b // n})")
    chk(st["baia"]["waterNodes"] > 50, f"baía: {st['baia']['waterNodes']} nós de água")
    w, h, d = load(f"{prefix}_lago_cima.ppm")
    c = px(d, w, w // 2, h // 2)
    chk(c[2] > c[0] + 30 and c[2] > c[1], f"lago profundo visto de cima: azul domina {c}")
    # tromba d'água: coluna escura no céu (tubo de condensação)
    w, h, d = load(f"{prefix}_tromba.ppm")
    best = 0
    for x in range(16, w - 16, 2):
        col = sum(sum(px(d, w, x, y)) for y in range(10, int(h * 0.4), 2))
        side = sum(sum(px(d, w, x - 14, y)) + sum(px(d, w, x + 14, y)) for y in range(10, int(h * 0.4), 2)) / 2
        best = max(best, (side - col) / max(side, 1))
    chk(best > 0.05, f"tromba: tubo de condensação visível (contraste {best:.2f})")
    chk(st["tromba"]["debris"] > 0 and st["tornado"]["debris"] > 0, "detritos/spray instanciados nos vórtices")
    # furacão: olho com céu azul acima e parede de nuvens mais clara na faixa do horizonte
    w, h, d = load(f"{prefix}_furacao.ppm")
    top = px(d, w, w // 2, 10)
    chk(top[2] > top[0] + 25, f"olho do furacão: céu azul visível de dentro {top}")
    # matacões facetados instanciados nas margens dos lagos e no tálus da cordilheira
    chk(st["lago"]["rocks"] > 20, f"lago: {st['lago']['rocks']} matacões na margem")
    chk(st["cordilheira"]["rocks"] > 20, f"cordilheira: {st['cordilheira']['rocks']} matacões no tálus")
    # relâmpago nuvem-solo: canal brilhante, fino e longo na vertical; cena mais clara que o tornado sem raio
    r = st["relampago"]
    chk(r["lightning"] > 0.3 and r["cg"] == 1, f"relâmpago nuvem-solo no quadro (brilho {r['lightning']:.2f})")
    w, h, d = load(f"{prefix}_relampago.ppm")
    # canal: linha fina mais clara que o fundo 6 px à esquerda e à direita; segue o ziguezague (±3 px por linha)
    bright = []
    for y in range(h):
        row = set()
        for x in range(6, w - 6):
            c, l, rr = px(d, w, x, y), px(d, w, x - 6, y), px(d, w, x + 6, y)
            if min(c) > 180 and sum(c) > sum(l) + 40 and sum(c) > sum(rr) + 40:
                row.add(x)
        bright.append(row)
    run = {}
    bestRun = 0
    for y in range(h):
        nxt = {}
        for x in bright[y]:
            prev = max([run.get(x + k, 0) for k in range(-3, 4)] + [0])
            nxt[x] = prev + 1
            bestRun = max(bestRun, nxt[x])
        run = nxt
    chk(bestRun > h * 0.03, f"canal do raio visível: {bestRun} linhas contínuas de canal fino")
    def mean(name):
        w2, h2, d2 = load(f"{prefix}_{name}.ppm")
        return sum(sum(px(d2, w2, x, y)) for y in range(0, h2, 6) for x in range(0, w2, 6)) / ((h2 // 6 + 1) * (w2 // 6 + 1) * 3)
    chk(mean("relampago") > mean("tornado") * 1.05, f"o clarão ilumina a cena ({mean('relampago'):.0f} vs {mean('tornado'):.0f})")
    # céu real: noite sem lua com centenas de estrelas do catálogo; noite de lua cheia com o disco visível e menos estrelas
    chk(st["noite"]["stars"] > 500, f"noite: {st['noite']['stars']} estrelas e planetas desenhados")
    chk(st["lua"]["moon"] == 1 and st["lua"]["stars"] < st["noite"]["stars"], f"lua cheia no céu: luar apaga estrelas fracas ({st['lua']['stars']} visíveis)")
    w, h, d = load(f"{prefix}_noite.ppm")
    sky = [sum(px(d, w, x, y)) / 3 for y in range(0, h // 3, 4) for x in range(0, w, 4)]
    chk(sorted(sky)[len(sky) // 2] < 60, f"céu sem lua escuro (mediana {sorted(sky)[len(sky) // 2]:.0f})")
    w2, h2, d2 = load(f"{prefix}_lua.ppm")
    sky2 = [sum(px(d2, w2, x, y)) / 3 for y in range(0, h2 // 3, 4) for x in range(0, w2, 4)]
    chk(sorted(sky2)[len(sky2) // 2] > sorted(sky)[len(sky) // 2], "luar deixa o céu mais claro que a noite sem lua")
    return 0 if ok else 1

if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
