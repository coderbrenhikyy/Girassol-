// core/include/girassol/geo_bridge.hpp — v7.1 (E25): ponte World ↔ MotorMundoIntegrado.
// Decisões: (1) RNG PRÓPRIO (SplitMix64 semeado de cfg.seed), nunca toca World::rng — mesmo padrão do Omega;
// (2) chamado DEPOIS de World::step (1 tick = 1 h simulada); (3) o grafo causal vive no motor e é persistido como
// blob GTV8 junto ao snapshot do World; (4) o World só recebe de volta faultStress e biomass (deslizamento).
// Template sobre W: exige side(), cell(x,y) com elevation, slopeDeg, faultStress, biomass (float/double).
#pragma once
#include "girassol/fenomenos_e_inferencia.hpp"
#include <cmath>
#include <memory>
#include <vector>

namespace girassol::integrado {

struct ConfigPonte {
    double dt_s = 3600.0;               // 1 tick do World = 1 h
    double mpa_critico = 5.0;           // faultStress (MPa) que corresponde a tensão adimensional 1,0 (queda de tensão típica 1–10 MPa)
    double recorrencia_anos = 200.0;    // define a taxa de carga: (1−decaimento)·limiar / T_rec
    double lambda_fundo_por_ano = 1e-3; // taxa estocástica de fundo por célula em τ ≤ 0,45
    double limiar = 0.88;
    double fator_biomassa_deslizamento = 0.3;  // biomassa que sobra na célula após deslizamento
};

template <class W>
class PonteGeo {
public:
    static constexpr double kAno_s = 365.25 * 86400.0;
    PonteGeo(const W& w, uint64_t seed_mundo, ConfigPonte cfg = {}, ParametrosFisicos par = {})
        : cfg_(cfg), motor_(make(w, seed_mundo, cfg, par)) {}

    // Avança um tick. Devolve os nós novos (para o engine registrar em World::log).
    std::vector<NoEvento> passo(W& w) {
        const size_t antes = motor_.grafo().nos().size();
        const int n = w.side();
        motor_.passo(cfg_.dt_s, cfg_.lambda_fundo_por_ano / kAno_s, cfg_.limiar);
        for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x)
            w.cell(x, y).faultStress = static_cast<std::remove_reference_t<decltype(w.cell(x, y).faultStress)>>(
                motor_.celula(x, y).tensao_tectonica * cfg_.mpa_critico);
        std::vector<NoEvento> novos(motor_.grafo().nos().begin() + long(antes), motor_.grafo().nos().end());
        for (const auto& e : novos)
            if (e.tipo == TipoEvento::DESLIZAMENTO) {
                auto& b = w.cell(e.x, e.y).biomass;
                b = static_cast<std::remove_reference_t<decltype(b)>>(b * cfg_.fator_biomassa_deslizamento);
            }
        return novos;
    }
    std::vector<uint8_t> salvar() const { return motor_.salvar_tlv(); }
    const MotorMundoIntegrado& motor() const noexcept { return motor_; }
    MotorMundoIntegrado& motor() noexcept { return motor_; }
private:
    static MotorMundoIntegrado make(const W& w, uint64_t seed, const ConfigPonte& cfg, ParametrosFisicos par) {
        if (par.gr_b_principal <= 0.0) par.gr_b_principal = 1.0;  // ponte: Mw de principais segue Gutenberg–Richter (b = 1)
        par.taxa_tensao_por_s = (1.0 - par.decaimento_tensao) * cfg.limiar / (cfg.recorrencia_anos * kAno_s);
        MotorMundoIntegrado m(w.side(), w.side(), seed ^ 0x47454F42524944ULL, par);  // "GEOBRID"
        for (int y = 0; y < w.side(); ++y) for (int x = 0; x < w.side(); ++x) {
            const auto& c = w.cell(x, y); auto& f = m.celula(x, y);
            f.tensao_tectonica = double(c.faultStress) / cfg.mpa_critico;
            f.profundidade_agua_m = c.elevation < 0.f ? -double(c.elevation) : 0.0;
            f.inclinacao_rad = double(c.slopeDeg) * 3.14159265358979323846 / 180.0;
        }
        return m;
    }
    ConfigPonte cfg_;
    MotorMundoIntegrado motor_;
};

}  // namespace girassol::integrado
