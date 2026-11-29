// tests/test_fenomenos_e_inferencia.cpp — v7.1 (NaN em tempo_s, offset 32). NDEBUG é removido: assert tem de valer em Release (E8).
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

int main() {
    // F1: soluções analíticas
    assert(crc32_ieee(reinterpret_cast<const uint8_t*>("123456789"), 9) == 0xCBF43926u);  // vetor padrão CRC-32
    assert(std::abs(tsunami_velocidade_ms(4000.0) - std::sqrt(9.80665 * 4000.0)) < 1e-12);
    assert(std::abs(tsunami_velocidade_ms(4000.0) - 198.057) < 0.001);          // ≈ 713 km/h
    assert(std::abs(green_amplificacao(2500.0, 10.0) - std::pow(250.0, 0.25)) < 1e-12);
    assert(std::abs(green_amplificacao(16.0, 1.0) - 2.0) < 1e-12);            // (16)^(1/4)=2
    assert(std::abs(std::log10(momento_sismico_Nm(9.0)) - 22.6) < 1e-12);     // Hanks–Kanamori
    assert(std::abs(energia_sismica_J(9.0) / momento_sismico_Nm(9.0) - 1.6e-5) < 1e-18);  // Choy & Boatwright 1995
    assert(std::abs(energia_sismica_J(7.0) / energia_sismica_J(6.0) - 31.6227766) < 1e-5);  // ×10^1,5 por unidade de Mw
    assert(std::abs(tsunami_energia_por_area_Jm2(1.0) - 0.5 * 1025.0 * 9.80665) < 1e-9);
    {   // talude seco, c=0, φ=β ⇒ FS=1 (limite de Coulomb)
        const double b = 0.5;
        assert(std::abs(fator_seguranca_talude(0.0, 19500, 2.5, b, 0.0, b) - 1.0) < 1e-12);
        // poropressão total (u = γ z cos²β) e c=0 ⇒ FS=0
        assert(std::abs(fator_seguranca_talude(0.0, 19500, 2.5, b, 19500 * 2.5 * std::cos(b) * std::cos(b), 0.52)) < 1e-12);
        assert(fator_seguranca_talude(1.0, 19500, 2.5, 0.0, 0.0, 0.5) == 100.0);  // talude plano: sem divisão por zero
    }

    // F2: gatilho determinístico isolado (λ0 = 0) e RNG não consumido
    {
        MotorMundoIntegrado m(4, 4, 42);
        m.celula(1, 1).tensao_tectonica = 0.90;
        m.passo(1.0, 0.0, 0.88);
        assert(m.grafo().nos().size() == 1 && m.grafo().nos()[0].deterministico);
        assert(std::abs(m.grafo().nos()[0].magnitude - (5.5 + 3.2 * 0.90001)) < 1e-3);
    }
    // F3: cadeia terremoto → tsunami → deslizamento, DAG e explicação
    {
        MotorMundoIntegrado m(4, 4, 99);
        m.celula(1, 2).tensao_tectonica = 0.92; m.celula(1, 2).profundidade_agua_m = 2500.0;
        m.celula(2, 2).inclinacao_rad = 0.62; m.celula(2, 2).coesao_pa = 2200.0; m.celula(2, 2).poropressao_pa = 9000.0;
        m.passo(1.0, 0.0, 0.88);
        const auto& g = m.grafo();
        assert(g.nos().size() == 3 && g.nos()[1].tipo == TipoEvento::TSUNAMI && g.nos()[2].tipo == TipoEvento::DESLIZAMENTO);
        assert(g.nos()[2].magnitude < 1.0);
        assert(g.explicar_por_que(3).size() == 3 && g.explicar_por_que(1).size() == 1 && g.explicar_por_que(99).empty());
        assert(!m.grafo().ligar(3, 1) && !m.grafo().ligar(1, 1) && !m.grafo().ligar(1, 2));  // ciclo, laço, duplicata
    }
    // F4: agente — argmax (sem dependência de seed), A1/A4, A3
    {
        AgenteHomeostatico ag; ag.fome = 0.95; ag.sede = 0.10;
        ag.perceber_chat("FORRAGEAR");
        assert(ag.acao() == PoliticaAgente::EXPLORAR);   // A4: chat não escreve acao_
        SplitMix64 rng(7);
        (void)ag.decidir(rng, 6.0);
        assert(ag.mais_provavel() == PoliticaAgente::FORRAGEAR);
        AgenteHomeostatico sd; sd.fome = 0.1; sd.sede = 0.95; (void)sd.decidir(rng, 6.0);
        assert(sd.mais_provavel() == PoliticaAgente::BEBER_AGUA);
        AgenteHomeostatico al; al.injetar_alerta_ambiental(0.95); (void)al.decidir(rng, 6.0);   // saciado + alerta alto
        assert(al.mais_provavel() == PoliticaAgente::ABRIGO);
        ag.injetar_alerta_ambiental(0.95); (void)ag.decidir(rng, 6.0);                          // faminto: fome supera o alerta
        assert(ag.mais_provavel() == PoliticaAgente::FORRAGEAR);
        double s = 0; for (double p : al.probabilidades()) { assert(p > 0.0); s += p; }
        assert(std::abs(s - 1.0) < 1e-12);
        // frequência empírica ≈ probabilidade (qui-quadrado frouxo, 20000 amostras)
        AgenteHomeostatico a2; a2.fome = 0.6; a2.sede = 0.5; SplitMix64 r2(1); int cont[4] = {0, 0, 0, 0};
        for (int i = 0; i < 20000; ++i) ++cont[int(a2.decidir(r2, 3.0))];
        for (int k = 0; k < 4; ++k) assert(std::abs(cont[k] / 20000.0 - a2.probabilidades()[k]) < 0.015);
        // γ→∞ degenera em argmax sem NaN/overflow
        (void)a2.decidir(r2, 1e6); for (double p : a2.probabilidades()) assert(std::isfinite(p));
    }
    // F5: TLV — ida e volta, determinismo, grafo persistido
    {
        MotorMundoIntegrado a(3, 3, 12345);
        a.celula(0, 1).tensao_tectonica = 0.9; a.celula(0, 1).profundidade_agua_m = 3000.0;
        a.passo(1.0, 0.0, 0.88);
        auto blob = a.salvar_tlv();
        auto b = MotorMundoIntegrado::carregar_tlv(blob);
        assert(b.salvar_tlv() == blob);                                  // ida e volta bit a bit
        assert(b.grafo().nos().size() == a.grafo().nos().size() && !b.grafo().nos().empty());
        a.passo(1.0, 0.01); b.passo(1.0, 0.01);
        assert(a.salvar_tlv() == b.salvar_tlv());                        // continuação idêntica (RNG restaurado)
    }
    // F6: adversarial — todo bit invertido, todo truncamento, dimensões forjadas com CRC válido
    {
        MotorMundoIntegrado m(2, 2, 5); m.celula(0, 0).tensao_tectonica = 0.9; m.celula(0, 0).profundidade_agua_m = 3000.0; m.passo(1.0, 0.0);
        const auto blob = m.salvar_tlv();
        for (size_t i = 0; i < blob.size(); ++i) for (int bit = 0; bit < 8; ++bit) {
            auto c = blob; c[i] ^= uint8_t(1u << bit); assert(rejeita(c));
        }
        for (size_t n = 0; n < blob.size(); ++n) assert(rejeita(std::vector<uint8_t>(blob.begin(), blob.begin() + long(n))));
        auto f = blob; f[4] = f[5] = 0xFF; f[6] = f[7] = 0; f[8] = f[9] = 0xFF; f[10] = f[11] = 0; recrc(f); assert(rejeita(f));  // 65535×65535
        auto z = blob; z[4] = z[5] = z[6] = z[7] = 0; recrc(z); assert(rejeita(z));                                              // largura 0
        auto e = blob; e.insert(e.end() - 4, 0x00); recrc(e); assert(rejeita(e));                                                // byte excedente
        auto nf = blob; { const uint64_t nan = 0x7FF8000000000000ULL; for (int i = 0; i < 8; ++i) nf[32 + i] = uint8_t(nan >> (8 * i)); } recrc(nf); assert(rejeita(nf));  // NaN
        bool lancou = false; try { MotorMundoIntegrado(0, 5, 1); } catch (const std::invalid_argument&) { lancou = true; } assert(lancou);
        lancou = false; try { (void)m.celula(2, 0); } catch (const std::out_of_range&) { lancou = true; } assert(lancou);
    }
    // F7: estresse — 64×64, 300 passos, Poisson ligado; determinismo e invariantes
    {
        auto roda = [] { MotorMundoIntegrado m(64, 64, 2026);
            for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) { auto& c = m.celula(x, y); c.tensao_tectonica = 0.3 + 0.6 * ((x * 7 + y * 13) % 100) / 100.0; if (x < 32) c.profundidade_agua_m = 1500.0; }
            for (int t = 0; t < 300; ++t) m.passo(1.0, 0.002);
            return m; };
        auto a = roda(), b = roda();
        assert(a.salvar_tlv() == b.salvar_tlv());
        const auto& g = a.grafo(); assert(g.nos().size() > 100);
        for (const auto& ar : g.arestas()) { assert(g.nos()[ar.causa_id - 1].tick <= g.nos()[ar.efeito_id - 1].tick); assert(!g.alcanca(ar.efeito_id, ar.causa_id)); }
        for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) assert(std::isfinite(a.celula(x, y).tensao_tectonica));
        assert(rejeita(std::vector<uint8_t>{}));
        auto rt = MotorMundoIntegrado::carregar_tlv(a.salvar_tlv()); assert(rt.salvar_tlv() == a.salvar_tlv());
    }
    std::cout << "OK: test_fenomenos_e_inferencia (v7.1 base)\n";
}
