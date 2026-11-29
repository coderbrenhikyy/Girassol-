#!/usr/bin/env python3
"""Verifica os PPMs de tools/render_capture (mundo real renderizado no Filament): não vazio, dia ≫ noite, há vegetação
(verde) e água (azul), céu muda com a hora. Uso: check_render.py <prefixo> (espera <prefixo>_h0_*, _h12_*)."""
import struct, sys

def load(p):
    with open(p, "rb") as f:
        assert f.readline().strip() == b"P6"
        w, h = map(int, f.readline().split()); f.readline()
        return w, h, f.read()

def stats(p):
    w, h, d = load(p)
    n = w * h
    r = sum(d[0::3]) / n; g = sum(d[1::3]) / n; b = sum(d[2::3]) / n
    luma = 0.2126 * r + 0.7152 * g + 0.0722 * b
    # desvio padrão da luma (imagem não uniforme)
    lum = [0.2126 * d[i] + 0.7152 * d[i + 1] + 0.0722 * d[i + 2] for i in range(0, len(d), 3 * 7)]
    m = sum(lum) / len(lum); sd = (sum((x - m) ** 2 for x in lum) / len(lum)) ** 0.5
    green = sum(1 for i in range(0, len(d), 3 * 5) if d[i + 1] > d[i] * 1.25 and d[i + 1] > d[i + 2] * 1.1) / (n / 5)
    blue = sum(1 for i in range(0, len(d), 3 * 5) if d[i + 2] > d[i] * 1.3 and d[i + 2] > d[i + 1] * 1.05) / (n / 5)
    return luma, sd, green, blue

def main(prefix):
    ok = True
    def chk(c, msg):
        nonlocal ok
        print(("OK   " if c else "FALHA"), msg); ok = ok and c
    day = stats(f"{prefix}_h12_baixo.ppm"); night = stats(f"{prefix}_h0_baixo.ppm"); dayHi = stats(f"{prefix}_h12_alto.ppm")
    chk(day[1] > 15, f"imagem do dia não é uniforme (desvio {day[1]:.1f})")
    chk(day[0] > 2.0 * night[0], f"dia ({day[0]:.0f}) ≫ noite ({night[0]:.0f})")
    chk(night[0] < 90, f"noite escura ({night[0]:.0f})")
    chk(day[2] > 0.05, f"vegetação verde visível ({100*day[2]:.1f}% dos pixels)")
    chk(dayHi[3] > 0.03, f"água azul visível na vista alta ({100*dayHi[3]:.1f}%)")
    # regressão: halo rosado de bloom no topo (disco solar intenso demais)
    with open(f"{prefix}_h12_baixo.ppm","rb") as f:
        f.readline(); w,h=map(int,f.readline().split()); f.readline(); d=f.read()
    top=d[:w*3*20]; pink=sum(1 for i in range(0,len(top),3) if top[i]-top[i+1]>25 and top[i+2]-top[i+1]>25)
    chk(pink < 20, f"sem halo rosado no topo ({pink} px)")
    return 0 if ok else 1

if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
