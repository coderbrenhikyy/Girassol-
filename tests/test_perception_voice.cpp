// Projeto Girassol v3.1.0 — Lote 2: percepção acessível (surdos/mudos), propagação de alertas
// e identidade vocal distinta por cidadão.
#include "girassol/lifesystems.hpp"
#include "girassol/voice_ptbr.hpp"
#include "test_util.hpp"

using namespace girassol;

TEST(percepcao_canais_por_deficiencia) {
    World w(tu::smallCfg(81, 24));
    for (auto& e : w.events) e.active = false;
    // cópias por valor: forceEvent pode realocar w.events (referências antigas ficariam pendentes)
    WeatherEvent e = w.forceEvent(WeatherEventType::Tornado, 12, 12, 60);
    e.radiusCells = 2.0;
    Citizen ouvinte = w.citizens[0]; ouvinte.deaf = false; ouvinte.x = 12; ouvinte.y = 12;
    Citizen surdo = ouvinte; surdo.deaf = true;
    CHECK(perceiveEvent(w, ouvinte, e) == Channel::Audio);
    CHECK(perceiveEvent(w, surdo, e) == Channel::Visual);
    ouvinte.x = 12 + 5; surdo.x = 12 + 5;   // fora do raio, ao alcance do estrondo
    CHECK(perceiveEvent(w, ouvinte, e) == Channel::Audio);
    CHECK(perceiveEvent(w, surdo, e) != Channel::Audio);
    WeatherEvent q = w.forceEvent(WeatherEventType::Terremoto, 3, 3, 6.5);
    q.radiusCells = 2.0;
    Citizen s2 = surdo; s2.x = 3 + 6; s2.y = 3;
    CHECK(perceiveEvent(w, s2, q) == Channel::Tatil);   // vibração do solo
    Citizen morto = ouvinte; morto.alive = false;
    CHECK(perceiveEvent(w, morto, e) == Channel::Nenhum);
    CHECK(isDangerous(WeatherEventType::Tornado) && !isDangerous(WeatherEventType::ArcoIris));
}

TEST(percepcao_socorro_e_propagacao_libras) {
    Citizen falante, mudo, surdo;
    mudo.mute = true; surdo.deaf = true;
    CHECK(helpReaches(falante, falante, 3, true));
    CHECK(!helpReaches(falante, falante, 4, true));
    CHECK(!helpReaches(mudo, falante, 3, true));     // mudo não grita: depende de gestos/toque
    CHECK(helpReaches(mudo, falante, 2, true) && !helpReaches(mudo, falante, 2, false) && helpReaches(mudo, falante, 1, false));
    CHECK(!helpReaches(falante, surdo, 3, true) && helpReaches(falante, surdo, 2, true));

    World w(tu::smallCfg(83, 24));
    // relógio no período diurno (alcance de sinais = 2) antes de montar o cenário
    while (w.hourOfDay() < 9 || w.hourOfDay() > 15) w.step();
    CHECK(w.citizens.size() >= 3);
    if (w.citizens.size() < 3) return;
    for (auto& ev : w.events) ev.active = false;
    const std::uint32_t eid = w.forceEvent(WeatherEventType::Enchente, 4, 4, 800).id;
    for (auto& ev : w.events) if (ev.id == eid) ev.radiusCells = 1.0;
    // A (ouvinte, ao alcance do som) → B (surdo com LIBRAS a 2 células: só sinais) → C (mudo e surdo, adjacente a B: toque)
    for (auto& z : w.citizens) { z.x = 20; z.y = 20; }
    Citizen& A = w.citizens[0]; Citizen& B = w.citizens[1]; Citizen& C = w.citizens[2];
    for (Citizen* z : {&A, &B, &C}) { z->alive = true; z->ageYears = 30; }
    A.deaf = false; A.mute = false; A.knowledge |= TechLibras; A.x = 7; A.y = 4;   // d=3: ouve o estrondo
    B.deaf = true; B.mute = false; B.knowledge |= TechLibras; B.x = 9; B.y = 4;    // d=5: fora da visão (raio+3)
    C.deaf = true; C.mute = true; C.knowledge &= ~static_cast<std::uint32_t>(TechLibras); C.x = 10; C.y = 4;
    w.perceptionToday = PerceptionStats{};
    propagateAlerts(w);
    CHECK(A.alertEventId == static_cast<std::int64_t>(eid) && A.alertChannel == Channel::Audio);
    CHECK(B.alertEventId == static_cast<std::int64_t>(eid) && B.alertChannel == Channel::Libras);
    CHECK(C.alertEventId == static_cast<std::int64_t>(eid) && C.alertChannel == Channel::Tatil);
    CHECK(w.perceptionToday.audio >= 1 && w.perceptionToday.libras >= 1 && w.perceptionToday.tactile >= 1);
    // sem LIBRAS, o surdo a 2 células não recebe o alerta de voz
    B.knowledge &= ~static_cast<std::uint32_t>(TechLibras);
    propagateAlerts(w);
    CHECK(B.alertEventId < 0 && C.alertEventId < 0);
    CHECK(w.perceptionToday.missed >= 0);
}

TEST(voz_timbre_distinto_por_cidadao) {
    // 64 cidadãos do mesmo sexo/idade: todos os pares distinguíveis (distância normalizada por JND ≥ 0.5)
    for (bool f : {false, true}) {
        std::vector<VoiceProfile> vs;
        for (std::uint32_t id = 1; id <= 64; ++id) vs.push_back(voice::profileFor(f, 30.0, id));
        double minD = 1e9;
        for (std::size_t i = 0; i < vs.size(); ++i) for (std::size_t j = i + 1; j < vs.size(); ++j) minD = std::min(minD, voice::timbreDistance(vs[i], vs[j]));
        CHECK_MSG(minD >= 0.5, std::to_string(minD));
        for (const auto& v : vs) { CHECK(v.f0Hz > 60 && v.f0Hz < 400); CHECK(v.formantScale > 0.8 && v.formantScale < 1.4); }
    }
    // fundadores reais do mundo (mesmo sexo) também são distintos
    World w(tu::smallCfg(85, 16));
    for (std::size_t i = 0; i < w.citizens.size(); ++i)
        for (std::size_t j = i + 1; j < w.citizens.size(); ++j)
            if (w.citizens[i].female == w.citizens[j].female) CHECK(voice::timbreDistance(w.citizens[i].voice, w.citizens[j].voice) >= 0.5);
    // expressividade: urgência sobe F0 e ritmo; doença aumenta soprosidade; timbre-base preservado
    const VoiceProfile b = voice::profileFor(true, 25, 7);
    const VoiceProfile u = voice::expressive(b, 0.5, 1.0, 0.0);
    const VoiceProfile s = voice::expressive(b, 0.5, 0.0, 1.0);
    CHECK(u.f0Hz > b.f0Hz && u.rate > b.rate);
    CHECK(s.breathiness > b.breathiness);
    CHECK_NEAR(u.formantScale, b.formantScale, 1e-12);
    const auto pcm = voice::synthesize("Socorro, a água está subindo", u, 16000);
    CHECK(!pcm.empty());
    const double f0 = voice::estimateF0(pcm, 16000, 100, 400);
    CHECK(f0 > 0.8 * b.f0Hz);
}
