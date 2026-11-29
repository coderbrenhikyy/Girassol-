// tests/test_v71_omori_largura.cpp — v7.1: Omori–Utsu, largura de Green, energia de deslizamento, Δu hidrostático, TLV GTV8.
#undef NDEBUG
#include "girassol/fenomenos_e_inferencia.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace girassol::integrado;

static bool rejeita(const std::vector<uint8_t>& b) {
    try { (void)MotorMundoIntegrado::carregar_tlv(b); } catch (const std::exception&) { return true; }
    return false;
}
static void recrc(std::vector<uint8_t>& b) {
    b.resize(b.size() - 4); const uint32_t c = crc32_ieee(b.data(), b.size());
    for (int i = 0; i < 4; ++i) b.push_back(uint8_t(c >> (8 * i)));
}
static ParametrosFisicos sem_carga() { ParametrosFisicos p; p.taxa_tensao_por_s = 0.0; return p; }

int main() {
    // G1: Green com largura — (b1/b2)^(1/2)(h1/h2)^(1/4); padrão idêntico ao v7
    assert(std::abs(green_amplificacao(16.0, 1.0, 4.0, 1.0) - 4.0) < 1e-12);       // 2 · 2
    assert(std::abs(green_amplificacao(16.0, 1.0) - 2.0) < 1e-12);
    assert(green_amplificacao(16.0, 1.0, 0.0, 1.0) == 1.0);                        // largura inválida: neutro
    // G2: energia de deslizamento analítica e limites
    assert(std::abs(energia_deslizamento_Jm2(19500, 2.5, 30.0, M_PI / 2) - 19500 * 2.5 * 30.0) < 1e-6);
    assert(energia_deslizamento_Jm2(19500, 2.5, 30.0, 0.0) == 0.0);
    // G3: Omori — p≠1 e p=1 contra integração numérica (Simpson, malha logarítmica), e fronteiras
    auto num = [](double mm, double mmin, double t1, double t2, double a, double b, double p, double c) {
        const int N = 200000; const double u1 = std::log(t1 + c), u2 = std::log(t2 + c), h = (u2 - u1) / N;
        auto f = [&](double u) { const double t = std::exp(u) - c; return std::pow(10.0, a + b * (mm - mmin)) * std::pow(t + c, -p) * (t + c); };
        double s = f(u1) + f(u2); for (int i = 1; i < N; ++i) s += f(u1 + i * h) * (i % 2 ? 4 : 2); return s * h / 3.0; };
    for (double p : {1.08, 1.0, 0.9}) {
        const double e = omori_contagem_esperada(7.5, 5.0, 0.0, 30.0, -1.67, 0.91, p, 0.05);
        const double n = num(7.5, 5.0, 0.0, 30.0, -1.67, 0.91, p, 0.05);
        assert(std::abs(e - n) / n < 1e-6);
    }
    assert(omori_contagem_esperada(7.5, 5.0, 2.0, 1.0, -1.67, 0.91, 1.08, 0.05) == 0.0);
    assert(omori_contagem_esperada(7.5, 5.0, 0.0, 1.0, -1.67, 0.91, 1.08, 0.0) == 0.0);
    {   // aditividade: Λ(0,1)+Λ(1,5)=Λ(0,5)
        const double a = omori_contagem_esperada(8, 5, 0, 1, -1.67, .91, 1.08, .05), b = omori_contagem_esperada(8, 5, 1, 5, -1.67, .91, 1.08, .05);
        assert(std::abs(a + b - omori_contagem_esperada(8, 5, 0, 5, -1.67, .91, 1.08, .05)) < 1e-9);
    }
    // G4: simulação — média de réplicas em 1 dia ≈ Λ(0,1 d) (Poisson, 400 sementes, 4σ); Båth; causalidade
    {
        const double mw_principal = 5.5 + 3.2 * 0.90;  // τ=0,90
        const double lam = omori_contagem_esperada(mw_principal, 5.0, 0.0, 1.0, -1.67, 0.91, 1.08, 0.05);
        double soma = 0.0; const int R = 400;
        for (int s = 0; s < R; ++s) {
            MotorMundoIntegrado m(1, 1, 1000 + s, sem_carga());
            m.celula(0, 0).tensao_tectonica = 0.90;
            for (int t = 0; t < 144; ++t) m.passo(600.0, 0.0, 0.88);
            const auto& g = m.grafo(); assert(!g.nos().empty() && g.nos()[0].deterministico);
            int n = 0;
            for (size_t i = 1; i < g.nos().size(); ++i) {
                const auto& r = g.nos()[i]; assert(r.tipo == TipoEvento::TERREMOTO);
                assert(r.magnitude >= 5.0 - 1e-9 && r.magnitude <= mw_principal - 1.2 + 1e-9);  // Båth
                assert(r.energia > 0.0 && !r.deterministico); ++n;
            }
            assert(g.arestas().size() == size_t(n));
            for (const auto& a : g.arestas()) { assert(a.causa_id == 1); assert(g.nos()[a.causa_id - 1].tick <= g.nos()[a.efeito_id - 1].tick); }
            soma += n;
        }
        const double media = soma / R;
        assert(std::abs(media - lam) < 4.0 * std::sqrt(lam / R));
        std::cout << "  réplicas/dia: esperado " << lam << ", simulado " << media << "\n";
    }
    // G5: decaimento — contagem do dia 1 ≫ do dia 5 (razão ≈ razão Omori)
    {
        const double r_esp = omori_contagem_esperada(8.0, 5.0, 0, 1, -1.67, .91, 1.08, .05) / omori_contagem_esperada(8.0, 5.0, 4, 5, -1.67, .91, 1.08, .05);
        assert(r_esp > 10.0);
    }
    // G6: Δu do tsunami é exatamente ρ g η (acoplamento 1) e o deslizamento ganha energia > 0
    {
        MotorMundoIntegrado m(4, 4, 99, sem_carga());
        m.celula(1, 2).tensao_tectonica = 0.92; m.celula(1, 2).profundidade_agua_m = 2500.0;
        m.celula(2, 2).inclinacao_rad = 0.62; m.celula(2, 2).coesao_pa = 2200.0; m.celula(2, 2).poropressao_pa = 9000.0;
        m.passo(1.0, 0.0, 0.88);
        const auto& g = m.grafo(); assert(g.nos().size() >= 3 && g.nos()[1].tipo == TipoEvento::TSUNAMI);
        const double eta = g.nos()[1].magnitude;
        assert(std::abs(m.celula(2, 2).poropressao_pa - (9000.0 + 1025.0 * 9.80665 * eta)) < 1e-6);
        assert(g.nos()[2].tipo == TipoEvento::DESLIZAMENTO && g.nos()[2].magnitude < 1.0 && g.nos()[2].energia > 0.0);
        // largura 4× maior na origem dobra η (Green)
        auto p2 = sem_carga(); p2.largura_origem_m = 4.0;
        MotorMundoIntegrado m2(4, 4, 99, p2); m2.celula(1, 2).tensao_tectonica = 0.92; m2.celula(1, 2).profundidade_agua_m = 2500.0; m2.passo(1.0, 0.0, 0.88);
        assert(std::abs(m2.grafo().nos()[1].magnitude / eta - 2.0) < 1e-9);
    }
    // G7: TLV GTV8 com sequências ativas — ida e volta, continuação idêntica, adversarial
    {
        MotorMundoIntegrado a(3, 3, 7, sem_carga());
        a.celula(1, 1).tensao_tectonica = 0.95; a.passo(60.0, 0.0, 0.88); for (int i = 0; i < 20; ++i) a.passo(60.0, 0.0);
        assert(a.sequencias().size() == 1 && a.tempo_s() == 21 * 60.0);
        const auto blob = a.salvar_tlv();
        auto b = MotorMundoIntegrado::carregar_tlv(blob, sem_carga());
        assert(b.salvar_tlv() == blob && b.sequencias().size() == 1);
        for (int i = 0; i < 50; ++i) { a.passo(60.0, 0.0); b.passo(60.0, 0.0); }
        assert(a.salvar_tlv() == b.salvar_tlv());
        for (size_t i = 0; i < blob.size(); ++i) for (int bit = 0; bit < 8; ++bit) { auto c = blob; c[i] ^= uint8_t(1u << bit); assert(rejeita(c)); }
        for (size_t n = 0; n < blob.size(); ++n) assert(rejeita(std::vector<uint8_t>(blob.begin(), blob.begin() + long(n))));
        // sequência forjada com CRC válido: causa fora do grafo, célula fora da grade, t0 > tempo
        const size_t ini = blob.size() - 4 - 32;  // única sequência no fim
        { auto f = blob; for (int i = 0; i < 8; ++i) f[ini + i] = 0xFF; recrc(f); assert(rejeita(f)); }
        { auto f = blob; f[ini + 8] = 99; recrc(f); assert(rejeita(f)); }
        { auto f = blob; f[ini + 31] = 0x7E; recrc(f); assert(rejeita(f)); }  // t0_s enorme
        { auto f = blob; f[3] = '7'; recrc(f); assert(rejeita(f)); }          // formato antigo recusado
    }
    // G8: estresse — 64×64, 300 passos de 1 h simulada, determinismo e teto de nós
    {
        auto roda = [] { MotorMundoIntegrado m(64, 64, 2026);
            for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) { auto& c = m.celula(x, y); c.tensao_tectonica = 0.3 + 0.6 * ((x * 7 + y * 13) % 100) / 100.0; if (x < 32) c.profundidade_agua_m = 1500.0; }
            for (int t = 0; t < 300; ++t) m.passo(1.0, 0.002);
            return m; };
        auto a = roda(), b = roda(); assert(a.salvar_tlv() == b.salvar_tlv());
        assert(a.grafo().nos().size() <= GrafoCausal::kMaxNos);
        for (const auto& ar : a.grafo().arestas()) assert(!a.grafo().alcanca(ar.efeito_id, ar.causa_id));
    }
    // G9: b-valor emergente com GR nos principais (Aki, Mc=6,0) ∈ [0,85; 1,10]; 48×48, 200 anos em passos mensais
    {
        ParametrosFisicos p; p.gr_b_principal = 1.0; p.taxa_tensao_por_s = (1.0 - p.decaimento_tensao) * 0.88 / (200.0 * 31557600.0);
        MotorMundoIntegrado m(48, 48, 2026, p);
        for (int y = 0; y < 48; ++y) for (int x = 0; x < 48; ++x) m.celula(x, y).tensao_tectonica = 0.1 + 0.7 * ((x * 7 + y * 13) % 100) / 100.0;
        for (int t = 0; t < 12 * 200; ++t) m.passo(2629800.0, 1e-3 / 31557600.0, 0.88);  // 200 anos em passos de 1 mês
        const auto& g = m.grafo(); std::vector<int> inc(g.nos().size() + 1, 0); for (const auto& a : g.arestas()) ++inc[a.efeito_id];
        double soma = 0; int n = 0; for (const auto& no : g.nos()) if (no.tipo == TipoEvento::TERREMOTO && inc[no.id] == 0 && no.magnitude >= 6.0) { soma += no.magnitude; ++n; }
        const double b = std::log10(std::exp(1.0)) / (soma / n - 5.95);
        assert(n > 500 && b > 0.85 && b < 1.10);
        std::cout << "  b(Aki) emergente = " << b << " (n=" << n << ")\n";
    }
    std::cout << "OK: test_v71_omori_largura\n";
}
