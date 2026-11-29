// Projeto Girassol v3.1.0 — Lote 2: dinâmica intra-hospedeiro, farmacologia, feridas e sintomas.
#include "girassol/lifesystems.hpp"
#include "test_util.hpp"

using namespace girassol;

TEST(imunidade_passos_exatos) {
    using namespace immune_math;
    // Bernoulli exato (coeficientes congelados): composição == passo único, positividade, limite r/ρ
    for (double r : {-3.0, -0.5, 0.0, 0.8, 5.0}) {
        const double a = loadStep(loadStep(0.05, r, 6.0, 0.1), r, 6.0, 0.1);
        CHECK_NEAR(a, loadStep(0.05, r, 6.0, 0.2), 1e-12);
        for (double dt : {1e-3, 0.04, 1.0, 50.0}) {
            const double L = loadStep(0.05, r, 6.0, dt);
            CHECK(L >= 0.0 && std::isfinite(L));
            CHECK(L <= std::max(0.05, r / 6.0) + 1e-12);
        }
    }
    CHECK(loadStep(0.0, 5.0, 6.0, 1.0) == 0.0);           // sem patógeno não há geração espontânea
    CHECK_NEAR(loadStep(0.05, 3.0, 6.0, 1000.0), 0.5, 1e-9);   // capacidade suporte r/ρ
    // efetor linear exato para L fixo
    CHECK_NEAR(effectorStep(effectorStep(0.1, 0.3, 2, 0.1, 0.5), 0.3, 2, 0.1, 0.5), effectorStep(0.1, 0.3, 2, 0.1, 1.0), 1e-12);
    for (double dt : {0.01, 1.0, 100.0}) { const double E = effectorStep(0.2, 0.5, 3, 0.2, dt); CHECK(E >= 0 && E <= 1); }
    // farmacocinética: meia-vida exata
    CHECK_NEAR(drugDecay(1.0, 12.0, 12.0), 0.5, 1e-12);
    CHECK_NEAR(drugDecay(drugDecay(1.0, 12.0, 5.0), 12.0, 7.0), 0.5, 1e-12);
    // Emax: saturante, nula com resistência total
    CHECK(drugKill(1.0, 0.8, 0.0) > drugKill(0.1, 0.8, 0.0));
    CHECK(drugKill(1e9, 1.0, 0.0) <= 3.0 + 1e-9);
    CHECK(drugKill(1.0, 0.8, 1.0) == 0.0);
}

namespace {
/// Curso completo de uma infecção p num cidadão saudável; retorna {duração em h, pico de carga}.
std::pair<double, double> course(int p, bool tratar, double imm) {
    World w(tu::smallCfg(71, 12));
    Citizen& z = w.citizens.front();
    z.immunity = imm;
    auto& f = z.inf[static_cast<std::size_t>(p)];
    f = Infection{}; f.st = InfState::I; f.load = 0.05f; f.virulence = 1.0f;
    Citizen curandeiro = w.citizens[1];
    curandeiro.remedies.fill(50); curandeiro.skillHeal = 1.0;
    double peak = 0;
    const int maxH = static_cast<int>(3.2 * pathogenTable()[static_cast<std::size_t>(p)].infectDays * 24.0) + 48;
    for (int h = 1; h <= maxH; ++h) {
        if (tratar && h % 12 == 0) (void)administerRemedy(w, curandeiro, z, static_cast<RemedyType>(bestRemedyFor(p)), p);
        f.timerH += 1.0f;
        const bool fim = stepWithinHost(w, z, p, 1.0);
        peak = std::max(peak, static_cast<double>(f.load));
        CHECK(f.load >= 0.f && f.load <= 1.f && f.effector >= 0.f && f.effector <= 1.f && f.drug >= 0.f);
        if (fim) return {static_cast<double>(h), peak};
    }
    return {1e9, peak};
}
} // namespace

TEST(imunidade_curso_da_infeccao_e_tratamento) {
    for (int p = 0; p < kPathogens; ++p) {
        const double D = pathogenTable()[static_cast<std::size_t>(p)].infectDays * 24.0;
        const auto [dur, peak] = course(p, false, 0.8);
        CHECK_MSG(dur >= 0.25 * D && dur <= 3.0 * D + 1, pathogenTable()[static_cast<std::size_t>(p)].nome);
        CHECK(peak > 0.05 && peak <= 1.0);
        const auto [durT, peakT] = course(p, true, 0.8);
        if (remedyEfficacy(static_cast<RemedyType>(bestRemedyFor(p)), p) > 0.3) {
            CHECK_MSG(durT <= dur && peakT <= peak + 1e-6, pathogenTable()[static_cast<std::size_t>(p)].nome);
        }
    }
    // imunidade baixa (desnutrição/fadiga) ⇒ pico maior
    CHECK(course(0, false, 0.2).second >= course(0, false, 1.0).second);
}

TEST(imunidade_sintomas_acoplam_mobilidade) {
    World w(tu::smallCfg(73, 12));
    Citizen& z = w.citizens.front();
    CHECK(symptomsOf(z).severity < 1e-9 && std::string(symptomSummary(symptomsOf(z))) == "sem sintomas");
    z.inf[2].st = InfState::I; z.inf[2].load = 0.8f; z.inf[2].virulence = 1.0f;   // cólera
    const Symptoms s = symptomsOf(z);
    CHECK(s.severity > 0.5 && s.diarrhea > 0.5 && s.mobility < 0.7 && s.mobility >= 0.1);
    CHECK(std::string(symptomSummary(s)) == "diarreia e fraqueza");
    z.wound = 1.0;
    CHECK(symptomsOf(z).mobility < s.mobility);
}

TEST(imunidade_feridas_cicatrizam_e_curativo_ajuda) {
    World w(tu::smallCfg(75, 12));
    Citizen a = w.citizens[0];
    a.wound = 0.6; a.woundLoad = 0.1; a.immunity = 0.8; a.dressing = 0.0;
    Citizen b = a; b.dressing = 0.8;
    for (int h = 0; h < 24 * 5; ++h) { stepWounds(w, a, 1.0); stepWounds(w, b, 1.0); }
    CHECK(a.wound < 0.6 && b.wound < a.wound);
    CHECK(b.woundLoad <= a.woundLoad + 1e-12);
    // ferida suja sem imunidade pode evoluir para sepse; limites preservados
    Citizen c = w.citizens[0];
    c.wound = 1.0; c.woundLoad = 0.6; c.immunity = 0.0; c.health = 0.3;
    for (int h = 0; h < 24 * 20 && c.alive; ++h) { stepWounds(w, c, 1.0); CHECK(c.woundLoad >= 0 && c.woundLoad <= 1 && c.health >= 0); }
    // trauma de evento cria ferida
    Citizen& d = w.citizens[2];
    const double w0 = d.wound;
    harmCitizen(w, d, 0.1, "teste", true);
    CHECK(d.wound > w0 && d.woundLoad > 0);
    const double w1 = d.wound;
    harmCitizen(w, d, 0.1, "hipotermia", false);
    CHECK(d.wound == w1);
}
