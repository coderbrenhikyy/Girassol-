// Projeto Girassol v3.1.0 — Lote 2: namoro com histerese, orientação, apoio, conflito e luto.
#include "girassol/lifesystems.hpp"
#include "test_util.hpp"

using namespace girassol;

TEST(namoro_histerese_de_status) {
    using namespace romance_math;
    Affinity a, b;
    a.value = b.value = 0.40;
    CHECK(nextStatus(RomanceStatus::Conhecido, a, b, true, true) == RomanceStatus::Amizade);
    a.value = b.value = 0.25;   // entre os limiares de descida (0.15) e subida (0.35): permanece
    CHECK(nextStatus(RomanceStatus::Amizade, a, b, true, true) == RomanceStatus::Amizade);
    CHECK(nextStatus(RomanceStatus::Conhecido, a, b, true, true) == RomanceStatus::Conhecido);
    a.attraction = b.attraction = 0.45;
    CHECK(nextStatus(RomanceStatus::Amizade, a, b, true, true) == RomanceStatus::Interesse);
    CHECK(nextStatus(RomanceStatus::Amizade, a, b, false, true) == RomanceStatus::Amizade);   // sem atração mútua possível
    a.attraction = b.attraction = 0.65; a.value = b.value = 0.6;
    CHECK(nextStatus(RomanceStatus::Interesse, a, b, true, true) == RomanceStatus::Namoro);
    CHECK(nextStatus(RomanceStatus::Interesse, a, b, true, false) == RomanceStatus::Interesse);  // já comprometido
    a.trust = b.trust = 0.7; a.hoursTogether = b.hoursTogether = 320;
    CHECK(nextStatus(RomanceStatus::Namoro, a, b, true, true) == RomanceStatus::Parceria);
    a.conflict = 0.9; a.trust = 0.2;
    CHECK(nextStatus(RomanceStatus::Parceria, a, b, true, true) == RomanceStatus::Rompido);
    a.conflict = b.conflict = 0.1;
    CHECK(nextStatus(RomanceStatus::Rompido, a, b, true, true) == RomanceStatus::Amizade);
    // relaxação exata
    CHECK_NEAR(relax(relax(0.2, 0.8, 24, 5), 0.8, 24, 7), relax(0.2, 0.8, 24, 12), 1e-12);
    double at = 0.0;
    for (int i = 0; i < 500; ++i) { const double n = attractionStep(at, 0.9, 1.0, 0.05); CHECK(n >= at && n <= 1.0); at = n; }
    CHECK(attractionStep(0.5, 0.1, 1.0, 0.05) < 0.5);   // incompatibilidade reduz atração
}

TEST(namoro_orientacao_compatibilidade_e_dunbar) {
    using namespace romance_math;
    World w(tu::smallCfg(61, 16));
    Citizen a = w.citizens[0], b = w.citizens[1];
    a.female = true; b.female = false;
    a.orientation = 0; CHECK(attractedTo(a, b));
    a.orientation = 1; CHECK(!attractedTo(a, b));
    b.female = true; CHECK(attractedTo(a, b));
    a.orientation = 2; CHECK(attractedTo(a, b));
    CHECK_NEAR(compatibility(a, b), compatibility(b, a), 1e-12);   // simetria
    const double c = compatibility(a, b); CHECK(c >= 0 && c <= 1);
    // memória social limitada (Dunbar): nunca passa de 24 e preserva o parceiro
    Citizen z = w.citizens[0];
    z.affinities.clear(); z.partnerId = 1000;
    bond(z, 1000).value = 0.0;
    for (std::uint32_t k = 2000; k < 2100; ++k) bond(z, k).value = 0.5;
    CHECK(z.affinities.size() == 24);
    CHECK(findBond(z, 1000) != nullptr);
    // orientação sorteada: maioria heterossexual, minoria homo/bi presente na população de 4000
    int cnt[3] = {0, 0, 0};
    for (int i = 0; i < 4000; ++i) { Citizen n = makeCitizen(w, 5, 5, 20, nullptr, nullptr, -1); if (n.orientation < 3) cnt[n.orientation]++; }
    CHECK(cnt[0] > 3300 && cnt[1] > 80 && cnt[2] > 80);
}

TEST(namoro_apoio_ciume_e_luto) {
    World w(tu::smallCfg(63, 16));
    Citizen& a = w.citizens[0];
    Citizen& b = w.citizens[1];
    a.partnerId = b.id; b.partnerId = a.id;
    b.x = a.x; b.y = a.y;
    bond(a, b.id).status = RomanceStatus::Namoro; bond(b, a.id).status = RomanceStatus::Namoro;
    // apoio: b faminto recebe comida de a
    b.gutKcal = 100; a.foodKcal = 2000;
    const double tr0 = bond(b, a.id).trust;
    stepRelationships(w, a, 1.0);
    CHECK(b.gutKcal > 100 && a.foodKcal < 2000);
    CHECK(bond(b, a.id).trust > tr0);
    // luto: morte do parceiro zera parceria e gera luto que decai com τ = 30 dias
    killCitizen(w, b, "teste");
    CHECK(a.partnerId == -1 && a.grief > 0.9);
    const double g0 = a.grief, m0 = a.mood;
    for (int h = 0; h < 48; ++h) stepRelationships(w, a, 1.0);
    CHECK(a.grief < g0 && a.grief > 0.8);
    CHECK(a.mood < m0 + 1e-9 || a.mood < 0.6);
}

TEST(namoro_emerge_na_sociedade) {
    World w(tu::smallCfg(65, 20));
    w.stepN(24 * 120);
    int amizades = 0, outros = 0;
    for (const auto& z : w.citizens) for (const auto& f : z.affinities) {
        if (f.status == RomanceStatus::Amizade) ++amizades;
        if (f.status >= RomanceStatus::Interesse) ++outros;
        CHECK(f.trust >= 0 && f.trust <= 1 && f.attraction >= 0 && f.attraction <= 1 && f.conflict >= 0 && f.conflict <= 1);
    }
    CHECK(amizades + outros > 0);
    for (const auto& z : w.citizens) if (z.alive) { CHECK(z.mood >= 0 && z.mood <= 1); CHECK(z.grief >= 0 && z.grief <= 1); }
}
