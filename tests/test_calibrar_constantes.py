import random, sys, os, unittest, math
sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'tools'))
import calibrar_constantes as c
class T(unittest.TestCase):
    def test_eta0_recupera_parametro(self):
        r = random.Random(1); d = [(m, 0.42 * (m - 6.5) + r.gauss(0, 0.02)) for m in [6.6 + 0.01 * i for i in range(250)]]
        k, se, n = c.eta0(d); self.assertAlmostEqual(k, 0.42, delta=4 * se + 0.005)
    def test_reta_recupera_parametros(self):
        r = random.Random(2); d = [(t, 5.5 + 3.2 * t + r.gauss(0, 0.05)) for t in [0.3 + 0.0025 * i for i in range(240)]]
        b, a, se, n = c.reta(d); self.assertAlmostEqual(a, 3.2, delta=4 * se); self.assertAlmostEqual(b, 5.5, delta=0.1)
    def test_b_aki_recupera_b1(self):
        r = random.Random(3); mc = 4.0; mws = [round((mc - 0.05) - math.log10(1 - r.random()) / 1.0, 1) for _ in range(20000)]
        b, se, n = c.bvalor(mws, mc); self.assertAlmostEqual(b, 1.0, delta=4 * se)
if __name__ == '__main__': unittest.main()
