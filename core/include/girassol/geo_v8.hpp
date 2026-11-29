// core/include/girassol/geo_v8.hpp — v8
// Falha finita (Okada 1985), ruptura com direção, tsunami 2D (águas rasas não lineares) sobre batimetria,
// réplicas em cascata (ETAS, Ogata 1988) e liberação de tensão sobre a área rompida.
// Unidades SI. x = leste, y = norte, z = elevação do fundo (m; negativo = mar).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <queue>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace girassol::geo8 {

constexpr double kPi = 3.14159265358979323846, kG = 9.80665, kAno = 365.25 * 86400.0, kDia = 86400.0;

struct Rng {  // SplitMix64
    uint64_t s;
    double u() noexcept {
        uint64_t z = (s += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL; z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return double((z ^ (z >> 31)) >> 11) * 0x1.0p-53;
    }
    int poisson(double m) noexcept {
        int n = 0;
        while (m > 0.0) { const double q = std::min(m, 30.0); m -= q; const double L = std::exp(-q); double p = 1.0; int k = 0;
            do { ++k; p *= u(); } while (p > L && k < 1000); n += k - 1; }
        return n;
    }
};

// ================= 1. Okada (1985): deslocamento vertical na superfície, falha retangular =================
// Sistema local: origem no início da aresta INFERIOR, x ao longo do strike, y para o lado "para cima do mergulho".
// d = profundidade da aresta inferior; U1 = rejeito direcional, U2 = rejeito de mergulho; Poisson nu.
inline double okada_uz(double x, double y, double d, double dip, double L, double W, double U1, double U2, double nu = 0.25) {
    const double sd = std::sin(dip), cd = std::cos(dip), p = y * cd + d * sd, q = y * sd - d * cd;
    const double k = 1.0 - 2.0 * nu;  // mu/(lambda+mu)
    auto f = [&](double xi, double eta) {
        const double R = std::sqrt(xi * xi + eta * eta + q * q);
        if (R < 1e-9) return 0.0;
        const double db = eta * sd - q * cd, X = std::sqrt(xi * xi + q * q);
        const double Reta = std::max(R + eta, 1e-12), Rxi = std::max(R + xi, 1e-12);
        double I4, I5;
        if (std::abs(cd) > 1e-6) {
            I4 = k / cd * (std::log(std::max(R + db, 1e-12)) - sd * std::log(Reta));
            I5 = (std::abs(xi) < 1e-9) ? 0.0
               : k * 2.0 / cd * std::atan((eta * (X + q * cd) + X * (R + X) * sd) / (xi * (R + X) * cd));
        } else { I4 = -k * q / (R + db); I5 = -k * xi * sd / (R + db); }
        const double uss = db * q / (R * Reta) + q * sd / Reta + I4 * sd;
        const double th = (std::abs(q) < 1e-9) ? 0.0 : std::atan(xi * eta / (q * R));
        const double uds = db * q / (R * Rxi) + sd * th - I5 * sd * cd;
        return -(U1 * uss + U2 * uds) / (2.0 * kPi);
    };
    return f(x, p) - f(x, p - W) - f(x - L, p) + f(x - L, p - W);
}

// ================= 2. Fonte sísmica finita =================
enum class Regime : uint8_t { Subduccao = 0, Transcorrente = 1, Inversa = 2, Normal = 3 };
struct Tectonica {
    Regime regime = Regime::Subduccao;
    double strike_graus = 0.0, mergulho_graus = 15.0;  // o mergulho cai à direita do strike (Aki & Richards)
    double topo_m = 5000.0, espessura_sismogenica_m = 50000.0;
};
struct Falha {
    double cx = 0, cy = 0;            // centro da projeção da aresta superior (m)
    double strike = 0, dip = 0, rake = 0, topo = 0, L = 0, W = 0, rejeito = 0, mw = 0;
    double frac_hipo = 0.5, vr = 2600.0;  // hipocentro ao longo de L (0..1); velocidade de ruptura (m/s)
};
constexpr double kMu = 4.0e10;  // Pa, rigidez crustal
inline double momento_Nm(double mw) { return std::pow(10.0, 1.5 * mw + 9.1); }
// Escalas empíricas (km): Strasser et al. (2010) para interface; Wells & Coppersmith (1994, comprimento em subsuperfície) para o resto.
inline void dimensoes_km(Regime r, double mw, double& L, double& W) {
    double a, b, c, d;
    switch (r) {
        case Regime::Subduccao:     a = -2.477; b = 0.585; c = -0.882; d = 0.351; break;
        case Regime::Transcorrente: a = -2.57;  b = 0.62;  c = -0.76;  d = 0.27;  break;
        case Regime::Inversa:       a = -2.42;  b = 0.58;  c = -1.61;  d = 0.41;  break;
        default:                    a = -1.88;  b = 0.50;  c = -1.14;  d = 0.35;  break;
    }
    L = std::pow(10.0, a + b * mw); W = std::pow(10.0, c + d * mw);
}
// A ruptura é centrada no epicentro em planta; a direção emerge da posição sorteada do hipocentro.
inline Falha criar_falha(const Tectonica& t, double mw, double ex, double ey, Rng& rng) {
    Falha f; f.mw = mw; f.strike = t.strike_graus * kPi / 180.0; f.dip = std::clamp(t.mergulho_graus, 1.0, 90.0) * kPi / 180.0;
    f.rake = (t.regime == Regime::Transcorrente ? 0.0 : t.regime == Regime::Normal ? -90.0 : 90.0) * kPi / 180.0;
    double L, W; dimensoes_km(t.regime, mw, L, W); f.L = L * 1000.0;
    f.topo = t.topo_m;
    const double Wmax = std::max(1000.0, (t.espessura_sismogenica_m - t.topo_m) / std::sin(f.dip));
    f.W = std::min(W * 1000.0, Wmax);
    f.rejeito = momento_Nm(mw) / (kMu * f.L * f.W);  // consistência de momento: M0 = mu L W D
    f.frac_hipo = 0.1 + 0.8 * rng.u();
    const double s = std::sin(f.strike), c = std::cos(f.strike), meia = 0.5 * f.W * std::cos(f.dip);
    f.cx = ex - c * meia; f.cy = ey + s * meia;  // aresta superior fica para cima do mergulho (à esquerda)
    return f;
}
// Fator de diretividade de Ben-Menahem para ruptura unilateral: >1 à frente, <1 atrás. theta = ângulo com a direção de ruptura.
inline double diretividade(double vr, double c_onda, double theta) { return 1.0 / (1.0 - (vr / c_onda) * std::cos(theta)); }
// Elevação cossísmica em (x,y) devida ao trecho [s0,s1] (m, ao longo do strike) da falha.
inline double uz_trecho(const Falha& f, double x, double y, double s0, double s1) {
    const double s = std::sin(f.strike), c = std::cos(f.strike);
    const double dx = x - f.cx, dy = y - f.cy;
    const double along = dx * s + dy * c + 0.5 * f.L - s0;
    const double left = -dx * c + dy * s + f.W * std::cos(f.dip);
    return okada_uz(along, left, f.topo + f.W * std::sin(f.dip), f.dip, s1 - s0, f.W,
                    f.rejeito * std::cos(f.rake), f.rejeito * std::sin(f.rake));
}
// Queda de tensão estática média (Pa): C·mu·D/W, C = 2/pi (direcional) ou 8/(3pi) (mergulho, nu = 0,25).
inline double queda_tensao_Pa(const Falha& f) {
    const double ss = std::cos(f.rake) * std::cos(f.rake);
    const double C = ss * 2.0 / kPi + (1.0 - ss) * 8.0 / (3.0 * kPi);
    return C * kMu * f.rejeito / std::min(f.W, f.L);
}

// ================= 3. Tsunami: águas rasas 2D, volumes finitos bem balanceado (Audusse et al. 2004) =================
// HLL + reconstrução hidrostática + MUSCL minmod + Heun; atrito de Manning semi-implícito; secagem/molhamento.
struct Agua {
    int nx, ny; double dx, manning = 0.025, seco = 1e-4; bool aberto = true;
    std::vector<double> z, h, hu, hv;
    Agua(int nx_, int ny_, double dx_) : nx(nx_), ny(ny_), dx(dx_), z(size_t(nx_) * ny_, -10.0), h(z.size(), 0.0), hu(z.size(), 0.0), hv(z.size(), 0.0) {
        if (nx < 1 || ny < 1 || dx <= 0 || double(nx) * ny > 4e6) throw std::invalid_argument("grade invalida");
    }
    size_t id(int i, int j) const { return size_t(j) * nx + i; }
    void repousar(double nivel = 0.0) { for (size_t k = 0; k < z.size(); ++k) { h[k] = std::max(0.0, nivel - z[k]); hu[k] = hv[k] = 0.0; } }
    double volume() const { double v = 0; for (double a : h) v += a; return v * dx * dx; }
    double dt_cfl() const {
        double s = 1e-9;
        for (size_t k = 0; k < h.size(); ++k) if (h[k] > seco) s = std::max(s, std::max(std::abs(hu[k]), std::abs(hv[k])) / h[k] + std::sqrt(kG * h[k]));
        return 0.25 * dx / s;
    }
    void passo(double dt) {
        const auto h0 = h, a0 = hu, b0 = hv;
        estagio(dt); estagio(dt);
        for (size_t k = 0; k < h.size(); ++k) {
            h[k] = 0.5 * (h0[k] + h[k]); hu[k] = 0.5 * (a0[k] + hu[k]); hv[k] = 0.5 * (b0[k] + hv[k]);
            if (h[k] <= seco) { hu[k] = hv[k] = 0.0; continue; }
            if (manning > 0) { const double V = std::hypot(hu[k], hv[k]) / h[k];
                const double fr = 1.0 + dt * kG * manning * manning * V / std::pow(h[k], 4.0 / 3.0); hu[k] /= fr; hv[k] /= fr; }
        }
    }
private:
    static double mm(double a, double b) { return a * b <= 0 ? 0.0 : (std::abs(a) < std::abs(b) ? a : b); }
    struct Q { double h, eta, un, ut; };
    void estagio(double dt) {
        std::vector<double> dh(h.size(), 0), dm(h.size(), 0), dn(h.size(), 0);
        for (int dir = 0; dir < 2; ++dir) {
            const int n = dir ? ny : nx, linhas = dir ? nx : ny;
            if (n < 2) continue;
            std::vector<Q> c(n), lo(n), hi(n); std::vector<size_t> ix(n);
            for (int l = 0; l < linhas; ++l) {
                for (int i = 0; i < n; ++i) { const size_t k = dir ? id(l, i) : id(i, l); ix[i] = k; const bool w = h[k] > seco;
                    c[i] = {h[k], h[k] + z[k], w ? (dir ? hv[k] : hu[k]) / h[k] : 0.0, w ? (dir ? hu[k] : hv[k]) / h[k] : 0.0}; }
                for (int i = 0; i < n; ++i) {
                    Q s{0, 0, 0, 0};
                    if (i > 0 && i < n - 1 && c[i - 1].h > seco && c[i].h > seco && c[i + 1].h > seco) {
                        s = {mm(c[i].h - c[i-1].h, c[i+1].h - c[i].h), mm(c[i].eta - c[i-1].eta, c[i+1].eta - c[i].eta),
                             mm(c[i].un - c[i-1].un, c[i+1].un - c[i].un), mm(c[i].ut - c[i-1].ut, c[i+1].ut - c[i].ut)};
                    }
                    lo[i] = {c[i].h - s.h / 2, c[i].eta - s.eta / 2, c[i].un - s.un / 2, c[i].ut - s.ut / 2};
                    hi[i] = {c[i].h + s.h / 2, c[i].eta + s.eta / 2, c[i].un + s.un / 2, c[i].ut + s.ut / 2};
                    // termo de fonte centrado (2ª ordem)
                    const double zl = lo[i].eta - lo[i].h, zr = hi[i].eta - hi[i].h;
                    dm_dir(dir, dm, dn, ix[i]) += -dt / dx * kG * 0.5 * (lo[i].h + hi[i].h) * (zr - zl);
                }
                for (int e = 0; e <= n; ++e) {
                    Q L, R;
                    if (e == 0) { R = lo[0]; L = R; if (!aberto) L.un = -R.un; }
                    else if (e == n) { L = hi[n - 1]; R = L; if (!aberto) R.un = -L.un; }
                    else { L = hi[e - 1]; R = lo[e]; }
                    const double zL = L.eta - L.h, zR = R.eta - R.h, zs = std::max(zL, zR);
                    const double hl = std::max(0.0, L.eta - zs), hr = std::max(0.0, R.eta - zs);
                    double F0 = 0, F1 = 0, F2 = 0;
                    if (hl > seco || hr > seco) {
                        const double cl = std::sqrt(kG * hl), cr = std::sqrt(kG * hr);
                        double sl = std::min(L.un - cl, R.un - cr), sr = std::max(L.un + cl, R.un + cr);
                        if (hl <= seco) sl = R.un - 2 * cr;
                        if (hr <= seco) sr = L.un + 2 * cl;
                        const double fl0 = hl * L.un, fr0 = hr * R.un, fl1 = fl0 * L.un + 0.5 * kG * hl * hl, fr1 = fr0 * R.un + 0.5 * kG * hr * hr;
                        if (sl >= 0) { F0 = fl0; F1 = fl1; }
                        else if (sr <= 0) { F0 = fr0; F1 = fr1; }
                        else { F0 = (sr * fl0 - sl * fr0 + sl * sr * (hr - hl)) / (sr - sl); F1 = (sr * fl1 - sl * fr1 + sl * sr * (fr0 - fl0)) / (sr - sl); }
                        F2 = F0 * (F0 >= 0 ? L.ut : R.ut);
                    }
                    if (e > 0) { const size_t k = ix[e - 1]; dh[k] -= dt / dx * F0;
                        dm_dir(dir, dm, dn, k) -= dt / dx * (F1 + 0.5 * kG * (L.h * L.h - hl * hl)); dm_dir(1 - dir, dm, dn, k) -= dt / dx * F2; }
                    if (e < n) { const size_t k = ix[e]; dh[k] += dt / dx * F0;
                        dm_dir(dir, dm, dn, k) += dt / dx * (F1 + 0.5 * kG * (R.h * R.h - hr * hr)); dm_dir(1 - dir, dm, dn, k) += dt / dx * F2; }
                }
            }
        }
        for (size_t k = 0; k < h.size(); ++k) {
            h[k] = std::max(0.0, h[k] + dh[k]); hu[k] += dm[k]; hv[k] += dn[k];
            if (h[k] <= seco) hu[k] = hv[k] = 0.0;
        }
    }
    static double& dm_dir(int dir, std::vector<double>& m, std::vector<double>& n, size_t k) { return dir ? n[k] : m[k]; }
};

// Batimetria real: grade ESRI ASCII (formato de exportação do GEBCO), linhas de norte para sul.
// Devolve z com y crescente para o norte. O cellsize deve ser convertido para metros por quem chama.
struct GradeAsc { int nx = 0, ny = 0; double cellsize = 0; std::vector<double> z; };
inline GradeAsc ler_asc(const std::string& caminho) {
    std::ifstream f(caminho); if (!f) throw std::runtime_error("arquivo ausente");
    GradeAsc g; std::string k; double v, nodata = -1e30; bool temNd = false;
    while (f >> std::ws && std::isalpha(f.peek())) { f >> k >> v; for (auto& ch : k) ch = char(std::tolower(ch));
        if (k == "ncols") g.nx = int(v); else if (k == "nrows") g.ny = int(v); else if (k == "cellsize") g.cellsize = v; else if (k == "nodata_value") { nodata = v; temNd = true; } }
    if (g.nx < 1 || g.ny < 1 || double(g.nx) * g.ny > 4e6 || !(g.cellsize > 0)) throw std::runtime_error("cabecalho ASC invalido");
    g.z.resize(size_t(g.nx) * g.ny);
    for (int j = g.ny - 1; j >= 0; --j) for (int i = 0; i < g.nx; ++i) { if (!(f >> v) || !std::isfinite(v) || (temNd && v == nodata)) throw std::runtime_error("dado ASC ausente ou invalido"); g.z[size_t(j) * g.nx + i] = v; }
    return g;
}

struct ResultadoTsunami { std::vector<double> eta_max, inundacao_max, chegada_s; double uz_max = 0; };
// Roda a fonte progressiva (cada trecho levanta o fundo quando a frente de ruptura chega) e propaga por 'duracao_s'.
inline ResultadoTsunami simular_tsunami(Agua& a, const Falha& f, double duracao_s, double limiar_chegada = 0.01) {
    a.repousar();
    const int ns = std::clamp(int(f.L / 20000.0) + 1, 1, 40);
    struct T { double t, s0, s1; }; std::vector<T> tr;
    for (int i = 0; i < ns; ++i) { const double s0 = f.L * i / ns, s1 = f.L * (i + 1) / ns; tr.push_back({std::abs(0.5 * (s0 + s1) - f.frac_hipo * f.L) / f.vr, s0, s1}); }
    std::sort(tr.begin(), tr.end(), [](const T& p, const T& q) { return p.t < q.t || (p.t == q.t && p.s0 < q.s0); });
    ResultadoTsunami r; r.eta_max.assign(a.h.size(), 0); r.inundacao_max.assign(a.h.size(), 0); r.chegada_s.assign(a.h.size(), -1);
    std::vector<double> acum(a.h.size(), 0); const std::vector<double> z0 = a.z;
    double t = 0; size_t prox = 0;
    while (t < duracao_s) {
        while (prox < tr.size() && tr[prox].t <= t) {
            for (int j = 0; j < a.ny; ++j) for (int i = 0; i < a.nx; ++i) { const size_t k = a.id(i, j);
                const double u = uz_trecho(f, (i + 0.5) * a.dx, (j + 0.5) * a.dx, tr[prox].s0, tr[prox].s1);
                a.z[k] += u; acum[k] += u; r.uz_max = std::max(r.uz_max, std::abs(acum[k])); }
            ++prox;
        }
        double dt = std::min(a.dt_cfl(), duracao_s - t); if (prox < tr.size()) dt = std::min(dt, std::max(1e-3, tr[prox].t - t));
        a.passo(dt); t += dt;
        for (size_t k = 0; k < a.h.size(); ++k) {
            if (a.h[k] <= 1e-2) continue;
            if (z0[k] < 0) { const double eta = a.h[k] + a.z[k]; r.eta_max[k] = std::max(r.eta_max[k], eta); if (r.chegada_s[k] < 0 && std::abs(eta) > limiar_chegada) r.chegada_s[k] = t; }
            else { r.inundacao_max[k] = std::max(r.inundacao_max[k], a.h[k]); if (r.chegada_s[k] < 0) r.chegada_s[k] = t; }
        }
    }
    return r;
}

// ================= 4. ETAS: toda réplica gera réplicas =================
struct ParEtas {
    double b = 1.0;                 // inclinação de Gutenberg–Richter (ver teste com dados USGS)
    double alfa = 0.9;              // produtividade ~ 10^(alfa (M - m0)); alfa < b
    double n_ramificacao = 0.4;     // filhos diretos por evento; < 1 garante extinção. 0,4 AJUSTADO para Båth ≈ 1,2 em M7
    double p = 1.08, c_dias = 0.05, duracao_dias = 365.0;
    double m0 = 4.0, mmax = 9.2;
    double produtividade(double m) const {
        const double D = mmax - m0, e = b - alfa;
        const double media = std::abs(e) < 1e-9 ? b * std::log(10.0) * D : b / e * (1.0 - std::pow(10.0, -e * D));
        return n_ramificacao * (1.0 - std::pow(10.0, -b * D)) / media * std::pow(10.0, alfa * (m - m0));
    }
    double sortear_mw(Rng& r, double teto) const { return m0 - std::log10(1.0 - r.u() * (1.0 - std::pow(10.0, -b * (teto - m0)))) / b; }
    double sortear_atraso_s(Rng& r) const {  // densidade (t+c)^-p truncada, p != 1
        const double q = 1.0 - p, A = std::pow(c_dias, q), B = std::pow(c_dias + duracao_dias, q);
        return std::max(0.0, std::pow(A + r.u() * (B - A), 1.0 / q) - c_dias) * kDia;
    }
    void validar() const { if (!(b > 0 && alfa >= 0 && n_ramificacao >= 0 && n_ramificacao < 1 && p > 1.0 && c_dias > 0 && mmax > m0)) throw std::invalid_argument("ETAS invalido"); }
};

struct Evento { uint64_t id = 0, pai = 0; double t_s = 0, x = 0, y = 0, mw = 0; uint32_t geracao = 0; };

// ================= 5. Motor: tensão por célula, fundo, cascata =================
struct ParMotor {
    ParEtas etas; Tectonica tect;
    double lado_celula_m = 4000.0, mpa_critico = 5.0, limiar = 0.88;
    double recorrencia_anos = 200.0, fundo_por_ano = 1e-3;
    size_t max_eventos_por_passo = 100000;
};
class Motor {
public:
    Motor(int n, uint64_t seed, ParMotor p = {}) : n_(n), rng_{seed}, par_(p), tau_(size_t(n > 0 && n <= 2048 ? n : 0) * size_t(n > 0 ? n : 0), 0.25) {
        if (tau_.empty()) throw std::invalid_argument("lado invalido");
        par_.etas.validar();
    }
    double& tensao(int x, int y) { return tau_.at(size_t(y) * n_ + x); }
    double tempo_s() const { return t_; }
    size_t pendentes() const { return fila_.size(); }
    const ParMotor& parametros() const { return par_; }
    struct Ocorrido { Evento ev; Falha falha; };
    // Agenda um evento externo (injeção pelo jogador/engine).
    void injetar(double x, double y, double mw) { fila_.push({0, 0, t_, x, y, std::clamp(mw, par_.etas.m0, par_.etas.mmax), 0}); }
    std::vector<Ocorrido> passo(double dt_s) {
        const double fim = t_ + dt_s, carga = (par_.limiar * 0.5) / (par_.recorrencia_anos * kAno) * dt_s;
        for (int y = 0; y < n_; ++y) for (int x = 0; x < n_; ++x) {
            double& s = tensao(x, y); s += carga;
            const double lam = par_.fundo_por_ano / kAno * std::exp(4.0 * std::max(0.0, s - 0.45));
            if (s >= par_.limiar || rng_.u() < -std::expm1(-lam * dt_s)) {
                // magnitude limitada pela tensão disponível; a liberação acontece quando o evento ocorre
                const double teto = par_.etas.m0 + (par_.etas.mmax - par_.etas.m0) * std::clamp(s, 0.05, 1.0);
                const double tq = t_ + rng_.u() * dt_s;
                fila_.push({0, 0, tq, (x + rng_.u()) * par_.lado_celula_m, (y + rng_.u()) * par_.lado_celula_m, par_.etas.sortear_mw(rng_, teto), 0});
                if (s >= par_.limiar) s = par_.limiar - 1e-9 - 0.05 * rng_.u();  // evita redisparo antes da ruptura
            }
        }
        std::vector<Ocorrido> saida;
        while (!fila_.empty() && fila_.top().t_s <= fim && saida.size() < par_.max_eventos_por_passo) {
            Evento e = fila_.top(); fila_.pop(); e.id = ++ultimo_id_;
            const Falha f = criar_falha(par_.tect, e.mw, e.x, e.y, rng_);
            liberar(f);
            const int filhos = rng_.poisson(par_.etas.produtividade(e.mw));
            const double s = std::sin(f.strike), c = std::cos(f.strike), larg = f.W * std::cos(f.dip);
            for (int k = 0; k < filhos; ++k) {
                const double ao = (rng_.u() - 0.5) * f.L, tr = (rng_.u() - 0.5) * larg;  // sobre a projeção da ruptura
                const double r = 1000.0 * (std::pow(1.0 - 0.99 * rng_.u(), -1.0) - 1.0) * 0.5, az = 2 * kPi * rng_.u();
                Evento ch{0, e.id, e.t_s + par_.etas.sortear_atraso_s(rng_), e.x + ao * s + tr * c + r * std::sin(az),
                          e.y + ao * c - tr * s + r * std::cos(az), par_.etas.sortear_mw(rng_, par_.etas.mmax), e.geracao + 1};
                const double ext = n_ * par_.lado_celula_m;
                if (ch.x >= 0 && ch.x < ext && ch.y >= 0 && ch.y < ext) fila_.push(ch);  // fora do mundo: descartada
            }
            saida.push_back({e, f});
        }
        t_ = fim;
        return saida;
    }
    // Estado completo (tensão, relógio, RNG, réplicas pendentes) + FNV-1a. Parâmetros vêm de quem carrega.
    std::vector<uint8_t> salvar() const {
        std::vector<uint8_t> b{'G', 'T', 'V', '9'};
        auto u64 = [&](uint64_t v) { for (int i = 0; i < 8; ++i) b.push_back(uint8_t(v >> (8 * i))); };
        auto f64 = [&](double d) { uint64_t k; std::memcpy(&k, &d, 8); u64(k); };
        u64(uint64_t(n_)); u64(rng_.s); f64(t_); u64(ultimo_id_); for (double v : tau_) f64(v);
        auto q = fila_; u64(q.size());
        while (!q.empty()) { const Evento e = q.top(); q.pop(); u64(e.pai); f64(e.t_s); f64(e.x); f64(e.y); f64(e.mw); u64(e.geracao); }
        u64(fnv(b.data(), b.size()));
        return b;
    }
    static Motor carregar(const std::vector<uint8_t>& b, ParMotor p = {}) {
        if (b.size() < 52 || std::memcmp(b.data(), "GTV9", 4) != 0) throw std::runtime_error("cabecalho invalido");
        const size_t fim = b.size() - 8; size_t o = fim;
        auto u64 = [&]() { if (o + 8 > b.size()) throw std::runtime_error("truncado"); uint64_t v = 0; for (int i = 0; i < 8; ++i) v |= uint64_t(b[o + i]) << (8 * i); o += 8; return v; };
        if (u64() != fnv(b.data(), fim)) throw std::runtime_error("soma de verificacao");
        o = 4;
        auto f64 = [&]() { const uint64_t k = u64(); double d; std::memcpy(&d, &k, 8); if (!std::isfinite(d)) throw std::runtime_error("nao finito"); return d; };
        const uint64_t n = u64();
        if (n < 1 || n > 2048 || n * n * 8 > b.size()) throw std::runtime_error("lado invalido");
        Motor m(int(n), 0, p); m.rng_.s = u64(); m.t_ = f64(); m.ultimo_id_ = u64(); for (double& v : m.tau_) v = f64();
        const uint64_t q = u64(); if (q > (fim - o) / 48) throw std::runtime_error("fila invalida");
        for (uint64_t i = 0; i < q; ++i) { Evento e; e.pai = u64(); e.t_s = f64(); e.x = f64(); e.y = f64(); e.mw = f64(); e.geracao = uint32_t(u64()); m.fila_.push(e); }
        if (o != fim) throw std::runtime_error("bytes excedentes");
        return m;
    }
private:
    static uint64_t fnv(const uint8_t* p, size_t n) { uint64_t h = 1469598103934665603ULL; for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ULL; return h; }
    // Libera a queda de tensão da ruptura nas células sob a sua projeção; ruptura menor que a célula pesa pela área.
    void liberar(const Falha& f) {
        const double s = std::sin(f.strike), c = std::cos(f.strike), larg = f.W * std::cos(f.dip), cel = par_.lado_celula_m;
        const double mx = f.cx + c * larg / 2, my = f.cy - s * larg / 2;  // centro em planta
        const double dtau = queda_tensao_Pa(f) / 1e6 / par_.mpa_critico;
        const double peso = std::min(1.0, f.L * std::max(larg, f.W * 0.05) / (cel * cel));
        const double alc = 0.5 * std::hypot(f.L, larg) + cel;
        const int x0 = std::max(0, int((mx - alc) / cel)), x1 = std::min(n_ - 1, int((mx + alc) / cel));
        const int y0 = std::max(0, int((my - alc) / cel)), y1 = std::min(n_ - 1, int((my + alc) / cel));
        for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
            const double dx = (x + 0.5) * cel - mx, dy = (y + 0.5) * cel - my;
            const double a = dx * s + dy * c, t = dx * c - dy * s;
            if (std::abs(a) <= std::max(f.L, cel) / 2 && std::abs(t) <= std::max(larg, cel) / 2) tensao(x, y) = std::max(0.0, tensao(x, y) - dtau * peso);
        }
    }
    struct Depois { bool operator()(const Evento& a, const Evento& b) const {
        if (a.t_s != b.t_s) return a.t_s > b.t_s;
        if (a.x != b.x) return a.x > b.x;
        return a.y > b.y; } };
    int n_; Rng rng_; ParMotor par_; std::vector<double> tau_; double t_ = 0; uint64_t ultimo_id_ = 0;
    std::priority_queue<Evento, std::vector<Evento>, Depois> fila_;
};

// ================= 6. Ponte com o World (campos elevation, faultStress, biomass) =================
// refino: subdivisões por célula para a água (4000 m / 8 = 500 m). Interpolar NÃO cria batimetria nova;
// para batimetria real, preencha Agua::z a partir de ler_asc().
template <class W>
Agua agua_do_mundo(const W& w, double lado_m, int refino) {
    const int n = w.side(); Agua a(n * refino, n * refino, lado_m / refino);
    auto el = [&](int x, int y) { return double(w.cell(std::clamp(x, 0, n - 1), std::clamp(y, 0, n - 1)).elevation); };
    for (int j = 0; j < a.ny; ++j) for (int i = 0; i < a.nx; ++i) {
        const double x = (i + 0.5) / refino - 0.5, y = (j + 0.5) / refino - 0.5; const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
        const double u = x - x0, v = y - y0;
        a.z[a.id(i, j)] = (1 - v) * ((1 - u) * el(x0, y0) + u * el(x0 + 1, y0)) + v * ((1 - u) * el(x0, y0 + 1) + u * el(x0 + 1, y0 + 1));
    }
    return a;
}

struct RelatorioPasso { std::vector<Motor::Ocorrido> sismos; int tsunamis = 0; double maior_inundacao_m = 0; };
// Chamar depois de World::step(). Sismo submarino com Mw >= mw_min roda o tsunami na grade refinada
// (superfície em repouso antes de cada evento: ondas de eventos distintos não se somam).
template <class W>
RelatorioPasso passo_no_mundo(W& w, Motor& m, double dt_s, int refino = 4, double mw_min = 6.5, double duracao_s = 3600.0) {
    RelatorioPasso r; const int n = w.side(); const double lado = m.parametros().lado_celula_m;
    r.sismos = m.passo(dt_s);
    for (const auto& o : r.sismos) {
        const int x = std::clamp(int(o.ev.x / lado), 0, n - 1), y = std::clamp(int(o.ev.y / lado), 0, n - 1);
        if (o.ev.mw < mw_min || w.cell(x, y).elevation >= 0) continue;
        Agua a = agua_do_mundo(w, lado, refino); const auto t = simular_tsunami(a, o.falha, duracao_s); ++r.tsunamis;
        for (int cy = 0; cy < n; ++cy) for (int cx = 0; cx < n; ++cx) {
            double soma = 0;
            for (int j = 0; j < refino; ++j) for (int i = 0; i < refino; ++i) { const double d = t.inundacao_max[a.id(cx * refino + i, cy * refino + j)];
                r.maior_inundacao_m = std::max(r.maior_inundacao_m, d); if (d > 0.5) soma += 1; }
            auto& b = w.cell(cx, cy).biomass;  // perde 70 % na fração inundada acima de 0,5 m (parâmetro de jogo)
            b = static_cast<std::remove_reference_t<decltype(b)>>(b * (1.0 - 0.7 * soma / (refino * refino)));
        }
    }
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) { auto& s = w.cell(x, y).faultStress;
        s = static_cast<std::remove_reference_t<decltype(s)>>(m.tensao(x, y) * m.parametros().mpa_critico); }
    return r;
}

}  // namespace girassol::geo8
