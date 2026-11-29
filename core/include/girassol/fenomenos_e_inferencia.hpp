// core/include/girassol/fenomenos_e_inferencia.hpp — v7.1
// v7.1: Omori–Utsu (Reasenberg–Jones) para réplicas, largura na lei de Green, energia potencial de deslizamento,
// Δu do tsunami por pressão hidrostática (sem constante livre), formato TLV "GTV8" com sequências de réplicas.
// Gatilhos físicos (terremoto → tsunami → deslizamento), grafo causal acíclico,
// agente homeostático por Energia Livre Esperada (aproximação gaussiana) e persistência TLV+CRC-32.
// Correções v7 sobre a proposta inicial: energia sísmica em Mw (Choy & Boatwright), unidades do tsunami,
// leitura do TLV com limites e tamanho exato, grafo persistido, adjacência O(V+E), sem números mágicos soltos.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace girassol::integrado {

struct SplitMix64 {
    uint64_t state;
    explicit constexpr SplitMix64(uint64_t seed) noexcept : state(seed) {}
    constexpr uint64_t next_u64() noexcept {
        uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31);
    }
    constexpr double next_unit() noexcept { return static_cast<double>(next_u64() >> 11) * 0x1.0p-53; }
};

inline uint32_t crc32_ieee(const uint8_t* data, size_t len) noexcept {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) { const uint32_t mask = 0u - (crc & 1u); crc = (crc >> 1) ^ (0xEDB88320u & mask); }
    }
    return ~crc;
}

// ---------- Física (fórmulas fechadas; cada uma testada contra solução analítica) ----------
constexpr double kG = 9.80665;          // m/s², gravidade padrão (CGPM 1901)
constexpr double kRhoAgua = 1025.0;     // kg/m³, água do mar

// Hanks & Kanamori (1979): Mw = (2/3)(log10 M0 − 9,1), M0 em N·m.
inline double momento_sismico_Nm(double mw) noexcept { return std::pow(10.0, 1.5 * mw + 9.1); }
// Energia irradiada: Choy & Boatwright (1995) — ajuste global Es = 1,6e-5·M0 (J; tensão aparente média 0,47 MPa).
// (A forma log Es = 4,4 + 1,5 M vale para Ms/Me, não para Mw; espalhamento > 1 ordem de grandeza por evento.)
constexpr double kRazaoEsM0 = 1.6e-5;
inline double energia_sismica_J(double mw) noexcept { return kRazaoEsM0 * momento_sismico_Nm(mw); }
// Celeridade de onda longa (águas rasas): c = sqrt(g h).
inline double tsunami_velocidade_ms(double h_m) noexcept { return std::sqrt(kG * std::max(0.0, h_m)); }
// Lei de Green (Green 1838): η2/η1 = (b1/b2)^(1/2) (h1/h2)^(1/4). Larguras do canal opcionais (padrão: iguais).
inline double green_amplificacao(double h_origem_m, double h_costa_m,
                                 double b_origem_m = 1.0, double b_costa_m = 1.0) noexcept {
    if (h_origem_m <= 0.0 || h_costa_m <= 0.0 || b_origem_m <= 0.0 || b_costa_m <= 0.0) return 1.0;
    return std::sqrt(b_origem_m / b_costa_m) * std::pow(h_origem_m / h_costa_m, 0.25);
}
// Energia potencial liberada por área horizontal (J/m²) numa queda de comprimento L ao longo do talude:
// γ z L senβ. Limite superior: não desconta o trabalho do atrito.
inline double energia_deslizamento_Jm2(double gamma_nm3, double z_m, double L_m, double beta_rad) noexcept {
    return std::max(0.0, gamma_nm3 * z_m * L_m * std::sin(beta_rad));
}
// Omori–Utsu na forma de Reasenberg & Jones (1989): λ(t,M) = 10^(a + b(Mm − M)) (t + c)^(−p), t em dias.
// Número esperado de réplicas de magnitude ≥ M_min em [t1, t2] dias após um choque principal Mm.
inline double omori_contagem_esperada(double mm, double m_min, double t1_dias, double t2_dias,
                                      double a, double b, double p, double c_dias) noexcept {
    if (t2_dias <= t1_dias || t1_dias < 0.0 || c_dias <= 0.0) return 0.0;
    const double prod = std::pow(10.0, a + b * (mm - m_min));
    const double x1 = t1_dias + c_dias, x2 = t2_dias + c_dias;
    const double I = (std::abs(p - 1.0) < 1e-12) ? std::log(x2 / x1)
                                                 : (std::pow(x1, 1.0 - p) - std::pow(x2, 1.0 - p)) / (p - 1.0);
    return prod * I;
}
// Energia potencial da onda por área (J/m²): ½ ρ g η².
inline double tsunami_energia_por_area_Jm2(double eta_m) noexcept { return 0.5 * kRhoAgua * kG * eta_m * eta_m; }
// Talude infinito com poropressão (Iverson 2000): FS = [c + (γ z cos²β − u) tanφ] / (γ z senβ cosβ).
inline double fator_seguranca_talude(double c_pa, double gamma_nm3, double z_m, double beta_rad,
                                     double u_pa, double phi_rad) noexcept {
    const double cb = std::cos(beta_rad), sb = std::sin(beta_rad);
    const double denom = gamma_nm3 * z_m * sb * cb;
    if (denom <= 1e-9) return 100.0;  // talude plano: sem tensão cisalhante motriz
    const double sigma_eff = std::max(0.0, gamma_nm3 * z_m * cb * cb - u_pa);
    return (c_pa + sigma_eff * std::tan(phi_rad)) / denom;
}

// Parâmetros ajustáveis. "calibração pendente" = ordem de grandeza plausível, sem ajuste a dados reais.
struct ParametrosFisicos {
    double gamma_solo_nm3 = 19500.0;     // peso específico saturado típico de areia siltosa (≈1,99 t/m³·g)
    double espessura_m = 2.5;            // z da camada deslizante
    double phi_rad = 0.5235987755982988; // 30°
    double h_costa_m = 10.0;             // profundidade de referência na costa
    double largura_origem_m = 1.0, largura_costa_m = 1.0;  // razão b1/b2 da lei de Green (1 = canal uniforme)
    // mapeamento tensão→Mw linear: τ=0,88 (limiar) → Mw 8,3; τ=1,1 (teto) → Mw 9,0 (máx. instrumental: 9,5).
    double mw_base = 5.5, mw_por_tensao = 3.2;
    double mw_min_tsunami = 6.8;         // limiar usual de tsunamigênese para terremoto submarino raso
    double prof_min_tsunami_m = 50.0;
    double eta0_por_mw_m = 0.35;         // η0 = eta0·(Mw−6,5) em águas profundas; ajustar com tools/calibrar_constantes.py
    double acoplamento_poro = 1.0;       // Δu = acoplamento · ρ g η_costa (pressão hidrostática; 0..1, sem constante livre)
    double comprimento_deslizamento_m = 30.0;  // L usado na energia potencial do deslizamento
    // Omori–Utsu / Reasenberg–Jones (1989), valores genéricos de Califórnia; Båth (1965): réplica máx. ≈ Mw − 1,2.
    double omori_a = -1.67, omori_b = 0.91, omori_p = 1.08, omori_c_dias = 0.05;
    double bath_delta = 1.2, mw_min_replica = 5.0, omori_duracao_dias = 365.0;
    int max_replicas_por_passo = 200;
    // Magnitude de TODOS os choques principais (limiar e estocásticos): Gutenberg–Richter truncado em [mw_base, Mmax(τ)]. 0 = desligado (v7: Mw = f(τ)).
    // Medido (48×48, 200 anos): Mw = f(τ) dá b≈0,27 (limiar domina); só nos estocásticos, b≈0,21; com GR em todos, b≈0,97.
    double gr_b_principal = 0.0;
    double decaimento_tensao = 0.25;     // fração de tensão retida após ruptura
    double taxa_tensao_por_s = 1e-5;     // carregamento tectônico
};

enum class TipoEvento : uint8_t { TERREMOTO = 1, TSUNAMI = 2, DESLIZAMENTO = 3 };

struct NoEvento {
    uint64_t id = 0, tick = 0;
    TipoEvento tipo = TipoEvento::TERREMOTO;
    int32_t x = 0, y = 0;
    double magnitude = 0.0;  // Mw (terremoto), η em m (tsunami), FS (deslizamento)
    double energia = 0.0;    // J (terremoto), J/m² (tsunami), 0 = não modelada (deslizamento)
    bool deterministico = false;
};
struct ArestaCausal { uint64_t causa_id = 0, efeito_id = 0; };
struct SequenciaReplicas { uint64_t causa_id = 0; int32_t x = 0, y = 0; double mw = 0.0, t0_s = 0.0; };

class GrafoCausal {
public:
    static constexpr size_t kMaxNos = 200000;
    uint64_t registrar(uint64_t tick, TipoEvento tipo, int x, int y, double mag, double energia, bool det) {
        if (nos_.size() >= kMaxNos) return 0;  // teto: devolve 0, e ligar(0, …) recusa
        const uint64_t id = static_cast<uint64_t>(nos_.size()) + 1ULL;
        nos_.push_back(NoEvento{id, tick, tipo, static_cast<int32_t>(x), static_cast<int32_t>(y), mag, energia, det});
        saida_.emplace_back(); entrada_.emplace_back();
        return id;
    }
    bool alcanca(uint64_t origem, uint64_t destino) const {
        if (origem == 0 || destino == 0 || origem > nos_.size() || destino > nos_.size()) return false;
        if (origem == destino) return true;
        std::vector<uint8_t> vis(nos_.size() + 1, 0);
        std::vector<uint64_t> pilha{origem};
        while (!pilha.empty()) {
            const uint64_t u = pilha.back(); pilha.pop_back();
            if (u == destino) return true;
            if (vis[u]) continue;
            vis[u] = 1;
            for (uint64_t v : saida_[u - 1]) pilha.push_back(v);
        }
        return false;
    }
    bool ligar(uint64_t causa, uint64_t efeito) {
        if (causa == 0 || efeito == 0 || causa > nos_.size() || efeito > nos_.size() || causa == efeito) return false;
        if (nos_[causa - 1].tick > nos_[efeito - 1].tick) return false;  // causalidade temporal
        if (alcanca(efeito, causa)) return false;                        // bloqueia ciclos
        for (uint64_t v : saida_[causa - 1]) if (v == efeito) return false;  // sem aresta duplicada
        arestas_.push_back({causa, efeito});
        saida_[causa - 1].push_back(efeito);
        entrada_[efeito - 1].push_back(causa);
        return true;
    }
    std::vector<uint64_t> explicar_por_que(uint64_t efeito) const {
        std::vector<uint64_t> cadeia;
        if (efeito == 0 || efeito > nos_.size()) return cadeia;
        std::vector<uint8_t> vis(nos_.size() + 1, 0);
        std::vector<uint64_t> pilha{efeito};
        while (!pilha.empty()) {
            const uint64_t u = pilha.back(); pilha.pop_back();
            if (vis[u]) continue;
            vis[u] = 1; cadeia.push_back(u);
            for (uint64_t c : entrada_[u - 1]) pilha.push_back(c);
        }
        return cadeia;
    }
    const std::vector<NoEvento>& nos() const noexcept { return nos_; }
    const std::vector<ArestaCausal>& arestas() const noexcept { return arestas_; }
private:
    std::vector<NoEvento> nos_;
    std::vector<ArestaCausal> arestas_;
    std::vector<std::vector<uint64_t>> saida_, entrada_;
};

// ---------- Agente: Energia Livre Esperada, aproximação gaussiana ----------
// G(π) = Σ_i (o_i(π) − c_i)² / (2σ²)  [risco: KL entre gaussianas de mesma variância]  −  curiosidade·I(π) [valor epistêmico].
// π* ∝ exp(−γ G(π)) (softmax; Friston et al. 2017). Probabilidades sempre > 0 (teorema A3).
enum class PoliticaAgente : int { FORRAGEAR = 0, BEBER_AGUA = 1, EXPLORAR = 2, ABRIGO = 3 };

class AgenteHomeostatico {
public:
    double fome = 0.20, sede = 0.20, curiosidade = 0.50, integridade = 1.00;

    // A4: texto do chat só altera o estado sensorial (alerta), nunca acao_.
    void perceber_chat(const std::string& msg) {
        if (msg.find("perigo") != std::string::npos || msg.find("terremoto") != std::string::npos)
            alerta_risco_ = std::min(1.0, alerta_risco_ + 0.45);
    }
    void injetar_alerta_ambiental(double risco) noexcept { alerta_risco_ = std::clamp(risco, 0.0, 1.0); }

    std::array<double, 4> energia_livre_esperada() const noexcept {
        struct Efeito { double dfome, dsede, exposicao, info; };
        static constexpr Efeito E[4] = {
            {-0.25, +0.05, 0.30, 0.2},  // FORRAGEAR
            {+0.03, -0.30, 0.30, 0.1},  // BEBER_AGUA
            {+0.05, +0.05, 0.50, 0.9},  // EXPLORAR
            {+0.04, +0.04, 0.02, 0.0}}; // ABRIGO
        constexpr double c_fome = 0.2, c_sede = 0.2, c_int = 1.0, sigma = 0.25;
        std::array<double, 4> G{};
        for (int i = 0; i < 4; ++i) {
            const double of = std::clamp(fome + E[i].dfome, 0.0, 1.0);
            const double os = std::clamp(sede + E[i].dsede, 0.0, 1.0);
            const double oi = std::clamp(integridade - alerta_risco_ * E[i].exposicao, 0.0, 1.0);
            const double risco = ((of - c_fome) * (of - c_fome) + (os - c_sede) * (os - c_sede) +
                                  (oi - c_int) * (oi - c_int)) / (2.0 * sigma * sigma);
            G[i] = risco - std::clamp(curiosidade, 0.0, 1.0) * E[i].info;
        }
        return G;
    }

    // A1: único escritor de acao_.
    PoliticaAgente decidir(SplitMix64& rng, double gamma = 4.0) noexcept {
        const auto G = energia_livre_esperada();
        double mx = -1e300;
        for (double g : G) mx = std::max(mx, -gamma * g);
        double soma = 0.0;
        for (int i = 0; i < 4; ++i) { probs_[i] = std::exp(-gamma * G[i] - mx); soma += probs_[i]; }
        for (auto& p : probs_) p /= soma;
        const double u = rng.next_unit();
        double acum = 0.0; int esc = 3;
        for (int i = 0; i < 4; ++i) { acum += probs_[i]; if (u < acum) { esc = i; break; } }
        acao_ = static_cast<PoliticaAgente>(esc);
        return acao_;
    }
    PoliticaAgente acao() const noexcept { return acao_; }
    const std::array<double, 4>& probabilidades() const noexcept { return probs_; }
    PoliticaAgente mais_provavel() const noexcept {
        return static_cast<PoliticaAgente>(std::max_element(probs_.begin(), probs_.end()) - probs_.begin());
    }
private:
    PoliticaAgente acao_ = PoliticaAgente::EXPLORAR;
    std::array<double, 4> probs_{0.25, 0.25, 0.25, 0.25};
    double alerta_risco_ = 0.0;
};

struct CelulaFisica {
    double tensao_tectonica = 0.25, profundidade_agua_m = 0.0, inclinacao_rad = 0.55;
    double poropressao_pa = 8000.0, coesao_pa = 4500.0;
};

class MotorMundoIntegrado {
public:
    static constexpr int kMaxLado = 4096;
    static constexpr uint64_t kMaxCelulas = 1ULL << 22;

    MotorMundoIntegrado(int largura, int altura, uint64_t seed, ParametrosFisicos p = {})
        : largura_(largura), altura_(altura), rng_(seed), par_(p) {
        if (largura <= 0 || altura <= 0 || largura > kMaxLado || altura > kMaxLado ||
            static_cast<uint64_t>(largura) * static_cast<uint64_t>(altura) > kMaxCelulas)
            throw std::invalid_argument("dimensoes invalidas");
        grade_.resize(static_cast<size_t>(largura) * static_cast<size_t>(altura));
    }
    CelulaFisica& celula(int x, int y) { return grade_.at(idx(x, y)); }
    const CelulaFisica& celula(int x, int y) const { return grade_.at(idx(x, y)); }
    GrafoCausal& grafo() noexcept { return grafo_; }
    const GrafoCausal& grafo() const noexcept { return grafo_; }
    uint64_t tick() const noexcept { return tick_; }
    double tempo_s() const noexcept { return tempo_s_; }
    const std::vector<SequenciaReplicas>& sequencias() const noexcept { return sequencias_; }
    const ParametrosFisicos& parametros() const noexcept { return par_; }

    void passo(double dt_s, double lambda0 = 0.002, double limiar = 0.88) {
        ++tick_;
        processar_replicas(dt_s);
        tempo_s_ += dt_s;
        for (int y = 0; y < altura_; ++y) for (int x = 0; x < largura_; ++x) {
            auto& c = celula(x, y);
            c.tensao_tectonica += par_.taxa_tensao_por_s * dt_s;
            const bool critico = c.tensao_tectonica >= limiar;
            bool estoc = false;
            if (!critico && lambda0 > 0.0) {
                const double hz = lambda0 * std::exp(4.0 * std::max(0.0, c.tensao_tectonica - 0.45));
                estoc = rng_.next_unit() < -std::expm1(-hz * dt_s);  // 1 − e^{−λ dt}, estável para λdt pequeno
            }
            if (!(critico || estoc)) continue;
            const double mw_max = par_.mw_base + par_.mw_por_tensao * std::clamp(c.tensao_tectonica, 0.0, 1.1);
            double mw = mw_max;
            if (par_.gr_b_principal > 0.0 && mw_max > par_.mw_base) {
                const double f = 1.0 - std::pow(10.0, -par_.gr_b_principal * (mw_max - par_.mw_base));
                mw = par_.mw_base - std::log10(1.0 - rng_.next_unit() * f) / par_.gr_b_principal;
            }
            const uint64_t eq = grafo_.registrar(tick_, TipoEvento::TERREMOTO, x, y, mw, energia_sismica_J(mw), critico);
            c.tensao_tectonica *= par_.decaimento_tensao;
            if (eq != 0 && par_.mw_min_replica < mw - par_.bath_delta)
                sequencias_.push_back({eq, int32_t(x), int32_t(y), mw, tempo_s_});
            if (c.profundidade_agua_m < par_.prof_min_tsunami_m || mw < par_.mw_min_tsunami) continue;
            const double amp = green_amplificacao(c.profundidade_agua_m, par_.h_costa_m, par_.largura_origem_m, par_.largura_costa_m);
            const double eta = par_.eta0_por_mw_m * (mw - 6.5) * amp;
            const uint64_t ts = grafo_.registrar(tick_, TipoEvento::TSUNAMI, x, y, eta, tsunami_energia_por_area_Jm2(eta), true);
            grafo_.ligar(eq, ts);
            if (x + 1 >= largura_) continue;
            auto& viz = celula(x + 1, y);
            viz.poropressao_pa += par_.acoplamento_poro * kRhoAgua * kG * eta;  // Δu = ρ g η
            const double fs = fator_seguranca_talude(viz.coesao_pa, par_.gamma_solo_nm3, par_.espessura_m,
                                                     viz.inclinacao_rad, viz.poropressao_pa, par_.phi_rad);
            if (fs < 1.0) {
                const uint64_t sl = grafo_.registrar(tick_, TipoEvento::DESLIZAMENTO, x + 1, y, fs,
                    energia_deslizamento_Jm2(par_.gamma_solo_nm3, par_.espessura_m, par_.comprimento_deslizamento_m, viz.inclinacao_rad), true);
                grafo_.ligar(ts, sl);
            }
        }
    }

    // ---------- TLV binário little-endian: "GTV8" w h tick rng tempo_s grade[5×f64] nNos nos[] nArestas arestas[] nSeq seq[] crc32 ----------
    std::vector<uint8_t> salvar_tlv() const {
        std::vector<uint8_t> b{'G', 'T', 'V', '8'};
        auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i))); };
        auto u64 = [&](uint64_t v) { for (int i = 0; i < 8; ++i) b.push_back(uint8_t(v >> (8 * i))); };
        auto f64 = [&](double d) { uint64_t k; std::memcpy(&k, &d, 8); u64(k); };
        u32(uint32_t(largura_)); u32(uint32_t(altura_)); u64(tick_); u64(rng_.state); f64(tempo_s_);
        for (const auto& c : grade_) { f64(c.tensao_tectonica); f64(c.profundidade_agua_m); f64(c.inclinacao_rad); f64(c.poropressao_pa); f64(c.coesao_pa); }
        u32(uint32_t(grafo_.nos().size()));
        for (const auto& n : grafo_.nos()) {
            u64(n.id); u64(n.tick); b.push_back(uint8_t(n.tipo)); u32(uint32_t(n.x)); u32(uint32_t(n.y));
            f64(n.magnitude); f64(n.energia); b.push_back(n.deterministico ? 1 : 0);
        }
        u32(uint32_t(grafo_.arestas().size()));
        for (const auto& a : grafo_.arestas()) { u64(a.causa_id); u64(a.efeito_id); }
        u32(uint32_t(sequencias_.size()));
        for (const auto& q : sequencias_) { u64(q.causa_id); u32(uint32_t(q.x)); u32(uint32_t(q.y)); f64(q.mw); f64(q.t0_s); }
        u32(crc32_ieee(b.data(), b.size()));
        return b;
    }

    static MotorMundoIntegrado carregar_tlv(const std::vector<uint8_t>& b, ParametrosFisicos p = {}) {
        if (b.size() < 48 || b[0] != 'G' || b[1] != 'T' || b[2] != 'V' || b[3] != '8') throw std::runtime_error("cabecalho TLV invalido");
        {
            uint32_t v = 0; for (int i = 0; i < 4; ++i) v |= uint32_t(b[b.size() - 4 + i]) << (8 * i);
            if (v != crc32_ieee(b.data(), b.size() - 4)) throw std::runtime_error("falha CRC-32");
        }
        const size_t fim = b.size() - 4; size_t off = 4;
        auto need = [&](uint64_t n) { if (n > fim - off) throw std::runtime_error("TLV truncado"); };
        auto u32 = [&]() { need(4); uint32_t v = 0; for (int i = 0; i < 4; ++i) v |= uint32_t(b[off + i]) << (8 * i); off += 4; return v; };
        auto u64 = [&]() { need(8); uint64_t v = 0; for (int i = 0; i < 8; ++i) v |= uint64_t(b[off + i]) << (8 * i); off += 8; return v; };
        auto f64 = [&]() { const uint64_t k = u64(); double d; std::memcpy(&d, &k, 8); if (!std::isfinite(d)) throw std::runtime_error("valor nao finito"); return d; };
        auto u8 = [&]() { need(1); return b[off++]; };

        const uint32_t w = u32(), h = u32();
        if (w == 0 || h == 0 || w > uint32_t(kMaxLado) || h > uint32_t(kMaxLado) || uint64_t(w) * h > kMaxCelulas)
            throw std::runtime_error("dimensoes invalidas");
        need(24 + uint64_t(w) * h * 40);  // tick+rng+tempo+grade antes de alocar
        MotorMundoIntegrado m(int(w), int(h), 0, p);
        m.tick_ = u64(); m.rng_.state = u64(); m.tempo_s_ = f64();
        if (m.tempo_s_ < 0.0) throw std::runtime_error("tempo negativo");
        for (auto& c : m.grade_) { c.tensao_tectonica = f64(); c.profundidade_agua_m = f64(); c.inclinacao_rad = f64(); c.poropressao_pa = f64(); c.coesao_pa = f64(); }
        const uint32_t nn = u32();
        need(uint64_t(nn) * 42);
        for (uint32_t i = 0; i < nn; ++i) {
            const uint64_t id = u64(), tk = u64(); const uint8_t tp = u8();
            const int32_t x = int32_t(u32()), y = int32_t(u32());
            const double mg = f64(), en = f64(); const bool dt = u8() != 0;
            if (id != i + 1 || tp < 1 || tp > 3) throw std::runtime_error("no invalido");
            m.grafo_.registrar(tk, TipoEvento(tp), x, y, mg, en, dt);
        }
        const uint32_t na = u32();
        need(uint64_t(na) * 16);
        for (uint32_t i = 0; i < na; ++i) { const uint64_t c = u64(), e = u64(); if (!m.grafo_.ligar(c, e)) throw std::runtime_error("aresta invalida"); }
        const uint32_t ns = u32();
        need(uint64_t(ns) * 32);
        for (uint32_t i = 0; i < ns; ++i) {
            SequenciaReplicas q; q.causa_id = u64(); q.x = int32_t(u32()); q.y = int32_t(u32()); q.mw = f64(); q.t0_s = f64();
            if (q.causa_id == 0 || q.causa_id > nn || q.x < 0 || q.y < 0 || q.x >= int32_t(w) || q.y >= int32_t(h) || q.t0_s < 0.0 || q.t0_s > m.tempo_s_)
                throw std::runtime_error("sequencia invalida");
            m.sequencias_.push_back(q);
        }
        if (off != fim) throw std::runtime_error("bytes excedentes");
        return m;
    }
private:
    // Poisson por inversão de Knuth em blocos de média ≤ 30 (soma de Poissons independentes é Poisson).
    int poisson(double media) {
        int n = 0;
        while (media > 0.0 && n < par_.max_replicas_por_passo) {
            const double m = std::min(media, 30.0); media -= m;
            const double L = std::exp(-m); double pr = 1.0; int k = 0;
            do { ++k; pr *= rng_.next_unit(); } while (pr > L && k < 1000);
            n += k - 1;
        }
        return std::min(n, par_.max_replicas_por_passo);
    }
    // Réplicas: contagem Poisson com média Omori–Utsu integrada no passo; magnitude Gutenberg–Richter truncada em [M_min, Mm − Båth].
    void processar_replicas(double dt_s) {
        constexpr double kDia = 86400.0;
        for (size_t i = 0; i < sequencias_.size();) {
            const auto q = sequencias_[i];
            const double t1 = (tempo_s_ - q.t0_s) / kDia, t2 = t1 + dt_s / kDia;
            const double m_max = q.mw - par_.bath_delta, m_min = par_.mw_min_replica;
            if (t1 >= par_.omori_duracao_dias || m_max <= m_min) { sequencias_.erase(sequencias_.begin() + long(i)); continue; }
            const double lam = omori_contagem_esperada(q.mw, m_min, std::max(0.0, t1), std::min(t2, par_.omori_duracao_dias),
                                                      par_.omori_a, par_.omori_b, par_.omori_p, par_.omori_c_dias);
            const int n = poisson(lam);
            const double fator = 1.0 - std::pow(10.0, -par_.omori_b * (m_max - m_min));
            for (int k = 0; k < n; ++k) {
                const double mag = m_min - std::log10(1.0 - rng_.next_unit() * fator) / par_.omori_b;
                const uint64_t id = grafo_.registrar(tick_, TipoEvento::TERREMOTO, q.x, q.y, mag, energia_sismica_J(mag), false);
                if (id != 0) grafo_.ligar(q.causa_id, id);
            }
            ++i;
        }
    }
    size_t idx(int x, int y) const {
        if (x < 0 || y < 0 || x >= largura_ || y >= altura_) throw std::out_of_range("celula fora da grade");
        return size_t(y) * size_t(largura_) + size_t(x);
    }
    int largura_, altura_;
    uint64_t tick_ = 0;
    double tempo_s_ = 0.0;
    SplitMix64 rng_;
    ParametrosFisicos par_;
    std::vector<CelulaFisica> grade_;
    GrafoCausal grafo_;
    std::vector<SequenciaReplicas> sequencias_;
};

}  // namespace girassol::integrado
