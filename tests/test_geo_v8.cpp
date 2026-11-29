// tests/test_geo_v8.cpp — validação contra referências externas e invariantes.
#include "girassol/geo_v8.hpp"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>
using namespace girassol::geo8;
static int falhas = 0, total = 0;
#define CHECK(c, ...) do { ++total; std::printf("%s ", (c) ? "[ OK ]" : (++falhas, "[FALHA]")); std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

static void okada() {
    const double d70 = 70 * kPi / 180;
    const double ss = okada_uz(2, 3, 4, d70, 3, 2, 1, 0), ds = okada_uz(2, 3, 4, d70, 3, 2, 0, 1);
    CHECK(std::abs(ss + 2.747e-3) < 1e-6, "Okada tabela 2, caso 2, direcional: %.6e (ref -2.747e-3)", ss);
    CHECK(std::abs(ds + 3.564e-2) < 1e-5, "Okada tabela 2, caso 2, mergulho:   %.6e (ref -3.564e-2)", ds);
}
static void escalas() {
    for (double m : {7.0, 8.0, 9.0}) { double L, W; dimensoes_km(Regime::Subduccao, m, L, W); const double A = std::pow(10.0, -3.476 + 0.952 * m);
        CHECK(std::abs(L * W / A - 1) < 0.12, "Strasser M%.1f: L=%.0f W=%.0f km; LxW/Area(OpenQuake)=%.3f", m, L, W, L * W / A); }
    Rng r{1}; Tectonica t; const Falha f = criar_falha(t, 9.1, 0, 0, r);
    CHECK(std::abs(kMu * f.L * f.W * f.rejeito / momento_Nm(9.1) - 1) < 1e-12, "M9.1: L=%.0f km W=%.0f km D=%.1f m dTau=%.1f MPa", f.L / 1e3, f.W / 1e3, f.rejeito, queda_tensao_Pa(f) / 1e6);
    CHECK(diretividade(2600, 3500, 0) > 1 && diretividade(2600, 3500, kPi) < 1, "diretividade: frente %.2f, costas %.2f", diretividade(2600, 3500, 0), diretividade(2600, 3500, kPi));
}
static void lago_e_massa() {
    Agua a(60, 50, 100); a.aberto = false;
    for (int j = 0; j < 50; ++j) for (int i = 0; i < 60; ++i) a.z[a.id(i, j)] = -40 + i + 15 * std::sin(0.4 * i) * std::cos(0.3 * j);
    a.repousar(); for (int k = 0; k < 400; ++k) a.passo(a.dt_cfl());
    double v = 0; for (size_t k = 0; k < a.h.size(); ++k) if (a.h[k] > 1e-3) v = std::max(v, std::hypot(a.hu[k], a.hv[k]) / a.h[k]);
    CHECK(v < 1e-8, "lago em repouso com ilhas: vmax = %.2e m/s", v);
    a.h[a.id(10, 25)] += 5; const double V0 = a.volume(); for (int k = 0; k < 600; ++k) a.passo(a.dt_cfl());
    CHECK(std::abs(a.volume() / V0 - 1) < 1e-9, "conservacao de massa (parede): erro relativo %.2e", std::abs(a.volume() / V0 - 1));
}
static void green_e_chegada(double dxg, bool exigir, double& amp) {
    const int n = int(300e3 / dxg); Agua a(n, 1, dxg); a.manning = 0;
    auto prof = [](double x) { return x < 80e3 ? 100.0 : x > 200e3 ? 25.0 : 100.0 - 75.0 * (x - 80e3) / 120e3; };
    for (int i = 0; i < n; ++i) a.z[i] = -prof((i + 0.5) * a.dx);
    a.repousar();
    for (int i = 0; i < n; ++i) { const double x = (i + 0.5) * a.dx, e = 0.2 * std::exp(-std::pow((x - 40e3) / 6e3, 2)); a.h[i] += e; a.hu[i] = a.h[i] * e * std::sqrt(kG / 100.0); }
    const int i1 = int(70e3 / a.dx), i2 = int(220e3 / a.dx); double m1 = 0, m2 = 0, t1 = 0, t2 = 0, t = 0;
    while (t < 9000) { const double dt = a.dt_cfl(); a.passo(dt); t += dt;
        const double e1 = a.h[i1] + a.z[i1], e2 = a.h[i2] + a.z[i2]; if (e1 > m1) { m1 = e1; t1 = t; } if (e2 > m2) { m2 = e2; t2 = t; } }
    double T = 0; for (double x = 70e3; x < 220e3; x += 10) T += 10 / std::sqrt(kG * prof(x));
    amp = m2 / m1; std::printf("       Green dx=%.0f m: %.3f\n", dxg, amp);
    if (!exigir) return;
    CHECK(std::abs(amp / std::pow(4.0, 0.25) - 1) < 0.07, "lei de Green 100->25 m: amplificacao %.3f (teoria 1.414)", amp);
    CHECK(std::abs((t2 - t1) / T - 1) < 0.03, "tempo de viagem: %.0f s (integral dx/sqrt(gh) = %.0f s)", t2 - t1, T);
}
static void synolakis() {
    const double d = 1, H = 0.0185, cot = 19.85, dx = 0.05, toe = 30.0, praia = toe + cot * d;
    Agua a(int((praia + 8) / dx), 1, dx); a.manning = 0; a.seco = 1e-6;
    for (int i = 0; i < a.nx; ++i) { const double x = (i + 0.5) * dx; a.z[i] = x < toe ? -d : -d + (x - toe) / cot; }
    a.repousar();
    const double g = std::sqrt(3 * H / (4 * d)), x1 = toe - std::acosh(std::sqrt(20.0)) / g, c = std::sqrt(kG * (d + H));
    for (int i = 0; i < a.nx; ++i) { const double x = (i + 0.5) * dx; if (a.z[i] < 0) { const double e = H / std::pow(std::cosh(g * (x - x1)), 2); a.h[i] += e; a.hu[i] = c * e; } }
    double R = 0, t = 0; while (t < 20) { const double dt = a.dt_cfl(); a.passo(dt); t += dt; for (int i = 0; i < a.nx; ++i) if (a.z[i] > 0 && a.h[i] > 5e-4) R = std::max(R, a.z[i]); }
    const double ref = 2.831 * std::sqrt(cot) * std::pow(H / d, 1.25);
    CHECK(std::abs(R / ref - 1) < 0.15, "runup de Synolakis (1987): R/d = %.4f (analitico %.4f, razao %.3f)", R, ref, R / ref);
}
static void refracao() {
    // Mesma distância, a partir do mesmo pulso: lado fundo (norte) deve receber antes do raso (sul), conforme c = sqrt(gh).
    const int n = 201; Agua a(n, n, 1000); a.manning = 0;
    auto prof = [](double y) { return 50.0 + 450.0 * y / 201e3; };
    for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) a.z[a.id(i, j)] = -prof((j + .5) * 1000);
    a.repousar();
    for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) a.h[a.id(i, j)] += std::exp(-(std::pow(i - 100, 2) + std::pow(j - 100, 2)) / 16.0);
    double mN = 0, mS = 0, tN = 0, tS = 0, t = 0; while (t < 2200) { const double dt = a.dt_cfl(); a.passo(dt); t += dt;
        const double eN = a.h[a.id(100, 160)] + a.z[a.id(100, 160)], eS = a.h[a.id(100, 40)] + a.z[a.id(100, 40)]; if (eN > mN) { mN = eN; tN = t; } if (eS > mS) { mS = eS; tS = t; } }
    double TN = 0, TS = 0; for (int k = 0; k < 6000; ++k) { TN += 10 / std::sqrt(kG * prof(100.5e3 + 10 * k + 5)); TS += 10 / std::sqrt(kG * prof(100.5e3 - 10 * k - 5)); }
    CHECK(tN < tS && std::abs((tS / tN) / (TS / TN) - 1) < 0.08, "batimetria inclinada: chegada fundo %.0f s, raso %.0f s; razao %.3f (raios %.3f)", tN, tS, tS / tN, TS / TN);
}
static void tsunami_falha() {
    auto roda = [](double hipo) { Agua a(100, 150, 4000); a.manning = 0.025;
        for (int j = 0; j < a.ny; ++j) for (int i = 0; i < a.nx; ++i) { const double x = (i + 0.5) * 4.0; a.z[a.id(i, j)] = x < 280 ? -3000 : x < 320 ? -3000 + (x - 280) * 73.75 : x < 340 ? -50 + (x - 320) * 2.5 : (x - 340) * 0.1; }
        Rng r{3}; Tectonica t; Falha f = criar_falha(t, 8.8, 200e3, 300e3, r); f.frac_hipo = hipo; return simular_tsunami(a, f, 3600); };
    const auto s = roda(0.1), s2 = roda(0.1), n = roda(0.9);
    double e = 0, inund = 0, dif = 0; for (size_t k = 0; k < s.eta_max.size(); ++k) { e = std::max(e, s.eta_max[k]); inund = std::max(inund, s.inundacao_max[k]); dif = std::max(dif, std::abs(s.eta_max[k] - n.eta_max[k])); }
    CHECK(std::isfinite(e) && e > 0.3 && e < 40 && s.uz_max > 0.5, "tsunami M8.8: uz_max %.2f m, crista max %.2f m, inundacao max %.2f m", s.uz_max, e, inund);
    CHECK(dif > 0.02, "direcao de ruptura muda o campo de ondas: diferenca max %.2f m", dif);
    CHECK(s.eta_max == s2.eta_max, "tsunami deterministico");
}
static void usgs(const char* csv) {
    std::ifstream f(csv); std::string l; if (!std::getline(f, l)) { CHECK(false, "CSV USGS ausente"); return; }
    double ini[4] = {0}, fim[4] = {0}; int ni = 0, nf = 0;
    while (std::getline(f, l)) { for (auto& ch : l) if (ch == ',') ch = ' '; std::istringstream s(l); int y; double m8, m7, m6, m5; s >> y >> m8 >> m7 >> m6 >> m5;
        double* v = y <= 2005 ? ini : fim; (y <= 2005 ? ni : nf)++; const double c[4] = {m5 + m6 + m7 + m8, m6 + m7 + m8, m7 + m8, m8}; for (int k = 0; k < 4; ++k) v[k] += c[k]; }
    // Máxima verossimilhança para contagens em classes unitárias: P(classe k) ~ q^k, q = 10^-b (classe M8+ aberta).
    auto bml = [](const double* c) { return std::log10((c[0]) / (c[1] + c[2] + c[3])); };
    const double b = bml(ini), b2 = bml(fim);
    CHECK(ni == 16 && nf == 16 && std::abs(b - 1.0) < 0.15, "USGS 1990-2005: b = %.3f; 2006-2021 (fora da amostra): b = %.3f", b, b2);
    for (int k = 1; k < 3; ++k) { const double prev = fim[0] * std::pow(10.0, -b * k);
        std::printf("[INFO] previsao 2006-2021 M>=%d com b de 1990-2005: %.0f previstos, %.0f observados (%+.0f%%)\n", 5 + k, prev, fim[k], 100 * (prev / fim[k] - 1)); }
}
static void etas() {
    ParEtas p; Rng r{7}; const int N = 400000; double soma = 0; for (int i = 0; i < N; ++i) soma += p.produtividade(p.sortear_mw(r, p.mmax));
    CHECK(std::abs(soma / N - p.n_ramificacao) < 0.05, "razao de ramificacao medida %.3f (alvo %.2f)", soma / N, p.n_ramificacao);
    double bath = 0; int ns = 0, gmax = 0, maiores = 0; const int R = 300;
    for (int s = 0; s < R; ++s) {
        std::vector<std::pair<double, int>> q{{7.0, 0}}; double mx = 0; size_t k = 0;
        while (k < q.size() && q.size() < 200000) { const auto [m, g] = q[k++]; const int n = r.poisson(p.produtividade(m));
            for (int i = 0; i < n; ++i) { const double mf = p.sortear_mw(r, p.mmax); q.push_back({mf, g + 1}); mx = std::max(mx, mf); gmax = std::max(gmax, g + 1); } }
        if (mx > 0) { bath += 7.0 - mx; ++ns; if (mx > 7.0) ++maiores; }
    }
    CHECK(gmax >= 5, "cascata: ate %d geracoes", gmax);
    CHECK(ns > R * 0.9 && std::abs(bath / ns - 1.2) < 0.25, "lei de Bath emergente (M7; n ajustado a ela): diferenca media %.2f (observado ~1.2); replica maior que o principal em %.1f%%", bath / ns, 100.0 * maiores / ns);
}
static void motor() {
    auto roda = [](uint64_t seed) { ParMotor p; p.recorrencia_anos = 5; Motor m(64, seed, p);
        for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) m.tensao(x, y) = 0.3 + 0.5 * ((x * 7 + y * 13) % 100) / 100.0;
        m.injetar(128e3, 128e3, 7.5); std::vector<double> o; int g = 0; bool causal = true;
        for (int t = 0; t < 24 * 120; ++t) for (const auto& e : m.passo(3600)) { o.push_back(e.ev.mw); o.push_back(e.ev.t_s); g = std::max<int>(g, e.ev.geracao); causal &= e.ev.pai < e.ev.id; }
        bool fin = true; for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) fin &= std::isfinite(m.tensao(x, y)) && m.tensao(x, y) >= 0;
        return std::make_tuple(o, g, causal && fin); };
    const auto [a, g, ok] = roda(5); const auto [b, g2, ok2] = roda(5); const auto [c, g3, ok3] = roda(6);
    CHECK(a == b && a != c, "motor deterministico por semente (%zu eventos)", a.size() / 2);
    CHECK(ok && g >= 2, "causalidade e tensao finita; geracoes %d", g);
    auto libera = [](double mw) { ParMotor p; p.fundo_por_ano = 0; p.recorrencia_anos = 1e12; p.etas.n_ramificacao = 0; Motor m(128, 1, p);
        for (int y = 0; y < 128; ++y) for (int x = 0; x < 128; ++x) m.tensao(x, y) = 0.8;
        m.injetar(256e3, 256e3, mw); (void)m.passo(1);
        double s = 0; for (int y = 0; y < 128; ++y) for (int x = 0; x < 128; ++x) s += 0.8 - m.tensao(x, y); return s; };
    const double s5 = libera(5), s6 = libera(6), s7 = libera(7), s8 = libera(8);
    CHECK(s5 < s6 && s6 < s7 && s7 < s8, "tensao liberada cresce com Mw: %.4f %.3f %.2f %.1f (soma adimensional)", s5, s6, s7, s8);
}
static void persistencia_e_mundo() {
    ParMotor p; p.recorrencia_anos = 5; Motor a(16, 9, p); a.injetar(10e3, 30e3, 8.0); (void)a.passo(3600);
    const auto blob = a.salvar(); Motor b = Motor::carregar(blob, p); CHECK(b.salvar() == blob && a.pendentes() > 0, "salvar/carregar bit a bit (%zu replicas pendentes)", a.pendentes());
    for (int i = 0; i < 200; ++i) { (void)a.passo(3600); (void)b.passo(3600); } CHECK(a.salvar() == b.salvar(), "continuacao identica");
    int rej = 0, n = 0; for (size_t i = 0; i < blob.size(); i += 7) { auto c = blob; c[i] ^= 1; ++n; try { (void)Motor::carregar(c, p); } catch (const std::exception&) { ++rej; } }
    for (size_t k = 0; k < blob.size(); k += 11) { ++n; try { (void)Motor::carregar({blob.begin(), blob.begin() + long(k)}, p); } catch (const std::exception&) { ++rej; } }
    CHECK(rej == n, "blobs corrompidos ou truncados rejeitados: %d/%d", rej, n);
    struct C { float elevation = 0, faultStress = 1; double biomass = 10; };
    struct M { std::vector<C> c = std::vector<C>(1024); int side() const { return 32; } C& cell(int x, int y) { return c[size_t(y * 32 + x)]; } const C& cell(int x, int y) const { return c[size_t(y * 32 + x)]; } } w;
    for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) w.cell(x, y).elevation = x < 22 ? -1500.f : x < 24 ? -20.f : float((x - 23) * 0.3);
    ParMotor q; q.fundo_por_ano = 0; q.etas.n_ramificacao = 0; Motor m(32, 2, q); m.injetar(60e3, 64e3, 8.8);
    const auto r = passo_no_mundo(w, m, 3600); double bio = 0; for (const auto& c : w.c) bio += c.biomass;
    CHECK(r.tsunamis == 1 && r.maior_inundacao_m > 0 && bio < 10240, "World -> sismo -> tsunami -> inundacao %.2f m; biomassa 10240 -> %.0f", r.maior_inundacao_m, bio);
}
static void asc() {
    { std::ofstream f("t.asc"); f << "ncols 3\nnrows 2\nxllcorner 0\nyllcorner 0\ncellsize 500\nNODATA_value -9999\n1 2 3\n4 5 6\n"; }
    const auto g = ler_asc("t.asc"); CHECK(g.nx == 3 && g.ny == 2 && g.z[0] == 4 && g.z[5] == 3, "leitor ESRI ASCII (norte->sul)");
    { std::ofstream f("t.asc"); f << "ncols 3\nnrows 2\ncellsize 500\n1 2 3\n4\n"; }
    bool rej = false; try { (void)ler_asc("t.asc"); } catch (const std::exception&) { rej = true; } CHECK(rej, "ASC truncado rejeitado"); std::remove("t.asc");
}
struct Cell { float elevation = 0, faultStress = 0; double biomass = 1; };
struct Mundo { int n = 16; std::vector<Cell> c = std::vector<Cell>(256); int side() const { return n; } const Cell& cell(int x, int y) const { return c[size_t(y * n + x)]; } };
int main(int argc, char** argv) {
    okada(); escalas(); lago_e_massa(); { double g1, g2, g3; green_e_chegada(200, false, g1); green_e_chegada(100, false, g2); green_e_chegada(50, true, g3); CHECK(g1 < g2 && g2 < g3, "Green converge com a resolucao"); } synolakis(); refracao(); tsunami_falha(); usgs(argc > 1 ? argv[1] : "data/usgs_mundo_1990_2021.csv"); etas(); motor(); persistencia_e_mundo(); asc();
    Mundo w; for (int y = 0; y < 16; ++y) for (int x = 0; x < 16; ++x) w.c[size_t(y * 16 + x)].elevation = float(x * 100 - 800);
    const Agua a = agua_do_mundo(w, 4000, 8); CHECK(a.nx == 128 && a.dx == 500 && a.z[a.id(0, 0)] == -800 && a.z[a.id(127, 0)] == 700, "ponte: 4 km refinado para %.0f m", a.dx);
    std::printf("%d verificacoes, %d falhas\n", total, falhas); return falhas != 0;
}
