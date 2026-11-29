#!/usr/bin/env python3
"""tools/calibrar_constantes.py — ajusta eta0_por_mw_m e (mw_base, mw_por_tensao) a dados reais.
Uso:
  calibrar_constantes.py eta  tsunami.csv   # colunas: mw, eta_m   (amplitude inicial em água profunda; ex.: NOAA/NCEI)
  calibrar_constantes.py mw   tensao.csv    # colunas: tensao, mw  (tensão adimensional = faultStress/mpa_critico)
  calibrar_constantes.py b    catalogo.csv  # coluna: mw          (b de Gutenberg–Richter por Aki 1965, com Mc)
Só biblioteca padrão. Saída: valor ajustado e erro-padrão. NÃO traz dados embutidos: sem catálogo real não há calibração."""
import csv, math, sys

def ler(path, cols):
    with open(path, newline='') as f:
        r = csv.DictReader(f); return [[float(row[c]) for c in cols] for row in r]

def eta0(dados):          # η = eta0·(Mw−6,5), mínimos quadrados pela origem, só Mw>6,5
    d = [(m - 6.5, e) for m, e in dados if m > 6.5]
    sxx = sum(x * x for x, _ in d); sxy = sum(x * y for x, y in d)
    k = sxy / sxx; res = sum((y - k * x) ** 2 for x, y in d)
    return k, math.sqrt(res / max(1, len(d) - 1) / sxx), len(d)

def reta(dados):          # mw = base + a·τ
    n = len(dados); sx = sum(t for t, _ in dados); sy = sum(m for _, m in dados)
    sxx = sum(t * t for t, _ in dados); sxy = sum(t * m for t, m in dados)
    a = (n * sxy - sx * sy) / (n * sxx - sx * sx); b = (sy - a * sx) / n
    res = sum((m - b - a * t) ** 2 for t, m in dados); se = math.sqrt(res / max(1, n - 2) / (sxx - sx * sx / n))
    return b, a, se, n

def bvalor(mws, mc):      # Aki (1965) com correção de binagem 0,1: b = log10(e)/(mean − (Mc − 0,05))
    x = [m for m in mws if m >= mc]; mean = sum(x) / len(x)
    b = math.log10(math.e) / (mean - (mc - 0.05)); return b, b / math.sqrt(len(x)), len(x)

if __name__ == '__main__':
    if len(sys.argv) != 3: sys.exit(__doc__)
    modo, path = sys.argv[1:]
    if modo == 'eta':
        k, se, n = eta0(ler(path, ['mw', 'eta_m'])); print(f"eta0_por_mw_m = {k:.4f} ± {se:.4f} (n={n})")
    elif modo == 'mw':
        b, a, se, n = reta(ler(path, ['tensao', 'mw'])); print(f"mw_base = {b:.3f}; mw_por_tensao = {a:.3f} ± {se:.3f} (n={n})")
    elif modo == 'b':
        mws = [r[0] for r in ler(path, ['mw'])]; mc = sorted(mws)[len(mws) // 5]; b, se, n = bvalor(mws, mc)
        print(f"b = {b:.3f} ± {se:.3f} (Mc={mc:.1f}, n={n})")
    else: sys.exit(__doc__)
