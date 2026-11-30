// Projeto Girassol — testes da meteorologia de mesoescala (GirassolMesoscaleWeather.hpp).
#include "girassol/GirassolMesoscaleWeather.hpp"
#include "test_util.hpp"

#include <cmath>
#include <cstdio>

using namespace girassol;
using namespace girassol::meso;

static const japan::JapanWorld& JW() { static const japan::JapanWorld w(20260101ULL); return w; }

TEST(meso_burgers_rott_perfil_analitico) {
    const BurgersRott b = BurgersRott::fromVmax(80.0, 150.0, 0.012);
    CHECK_NEAR(b.vmax(), 80.0, 1e-6);
    // o máximo fica em r = 1,1209 r_c
    double best = 0, rbest = 0;
    for (double r = 1; r < 2000; r += 0.5) if (b.tangential(r) > best) { best = b.tangential(r); rbest = r; }
    CHECK_NEAR(rbest / b.coreRadius, 1.1209, 0.005);
    // núcleo em rotação sólida (v ∝ r) e vórtice potencial longe (v → Γ/2πr)
    CHECK_NEAR(b.tangential(5.0) / b.tangential(2.5), 2.0, 0.01);
    CHECK_NEAR(b.tangential(3000.0), b.circulation / (2 * 3.14159265358979 * 3000.0), 1e-6);
    // sucção radial e corrente ascendente central
    double u, v, w; b.velocity(300.0, 0.0, 200.0, u, v, w);
    CHECK(u < 0);                 // vento para dentro
    CHECK(v > 0);                 // giro ciclônico (anti-horário)
    CHECK(w > 0);                 // ascensão
    CHECK_NEAR(b.vertical(100.0), 2.0 * 0.012 * 100.0, 1e-12);
}

TEST(meso_teoria_da_parcela_e_helicidade) {
    // setor quente úmido sob ar frio em altitude: CAPE de supercélula
    const ParcelResult hot = liftParcel({30.0, 21.0, 0.0, -11.0, 8.5});   // setor quente típico
    // ar seco e estável: sem CAPE
    const ParcelResult cold = liftParcel({18.0, 2.0, 0.0, -6.0, 5.0});
    std::printf("    CAPE quente/úmido = %.0f J/kg (LI %.1f K, NCL %.0f m) · ar frio/seco = %.0f J/kg\n", hot.cape, hot.liK, hot.lclM, cold.cape);
    CHECK(hot.cape > 2000.0 && hot.cape < 5000.0);
    const ParcelResult extreme = liftParcel({31.0, 23.0, 0.0, -14.0, 8.5});   // tipo Oklahoma, 3/5/1999
    CHECK(extreme.cape > hot.cape && extreme.cape < 8500.0);
    CHECK(hot.liK < -6.0);
    CHECK(cold.cape < 50.0);
    CHECK(hot.lclM > 500.0 && hot.lclM < 1200.0);   // NCL ≈ 125 m/K × (T − Td)
    // hodógrafa que gira no sentido horário com cisalhamento forte → SRH alta; sem cisalhamento → zero
    const double srh = stormRelativeHelicity(0.0, 8.0, 14.0, 12.0, 28.0, 8.0);
    const double flat = stormRelativeHelicity(5.0, 5.0, 5.0, 5.0, 5.0, 5.0);
    std::printf("    SRH 0–1 km (hodógrafa curva) = %.0f m²/s²\n", srh);
    CHECK(srh > 150.0);
    CHECK(std::fabs(flat) < 1e-9);
}

TEST(meso_escalas_ef_saffir_simpson_e_spray) {
    CHECK(efScale(45.0) == 1 && efScale(92.0) == 5);
    CHECK(efScale(45.0 / 1.0) >= 1);                                  // 162 km/h
    CHECK(efScale(330.0 / 3.6) == 5);                                 // 330 km/h
    CHECK(saffirSimpson(35) == 1 && saffirSimpson(45) == 2 && saffirSimpson(55) == 3 && saffirSimpson(65) == 4 && saffirSimpson(75) == 5);
    for (double v = 26.3; v <= 34.3; v += 0.5) { const double h = sprayCollarHeight(v); CHECK(h >= 35.0 && h <= 60.0); }
    CHECK(sprayCollarHeight(45.0) == 60.0);
}

TEST(meso_furacao_holland_olho_calmo_diametro_e_mare) {
    const double vmax = 62.0, rmax = 30e3;
    double best = 0, rb = 0;
    for (double r = 1e3; r < 400e3; r += 500) { const double v = hollandWind(r, rmax, vmax, 25.0); if (v > best) { best = v; rb = r; } }
    CHECK_NEAR(rb / rmax, 1.0, 0.08);
    CHECK_NEAR(best, vmax, 0.08 * vmax);
    CHECK(hollandWind(2e3, rmax, vmax, 25.0) < 0.2 * vmax);           // olho calmo
    // furacão injetado no sul atravessa a ilha: categoria, diâmetro, landfall, maré e ondas
    MesoscaleWeather m(JW(), 7);
    SevereEvent h; h.type = EventType::Hurricane; h.x = 1350e3; h.y = 120e3; h.vmax = 25.0; h.lifeH = 24 * 10;
    m.inject(h);
    double maxV = 0, minD = 1e9, maxD = 0, surge = 0, waves = 0; int cat = 0; bool land = false, eyeClear = false;
    for (int k = 0; k < 24 * 10; ++k) {
        m.step(1.0);
        for (const auto& e : m.active()) if (e.type == EventType::Hurricane) {
            maxV = std::max(maxV, e.vmax); cat = std::max(cat, e.rating);
            if (e.vmax >= 33) { minD = std::min(minD, 2 * e.outerRadius); maxD = std::max(maxD, 2 * e.outerRadius); }
            if (e.landfall) { land = true; surge = e.surgeM; waves = e.waveHeightM; }
            if (e.vmax >= 33 && m.cloudAt(e.x, e.y) == 0.0 && m.cloudAt(e.x + e.rmax, e.y) > 0.5) eyeClear = true;
        }
    }
    for (const auto& e : m.history()) if (e.type == EventType::Hurricane && e.landfall) { land = true; surge = e.surgeM; waves = e.waveHeightM; }
    std::printf("    furacão: Vmax %.0f m/s (cat. %d), diâmetro %.0f–%.0f km, landfall %s, maré %.1f m, ondas %.1f m\n",
                maxV, cat, minD / 1000, maxD / 1000, land ? "sim" : "não", surge, waves);
    CHECK(cat >= 3);
    CHECK(minD >= 180e3 - 1 && maxD <= 450e3 + 1);
    CHECK(land);
    CHECK(surge >= 2.5 && surge <= 6.0);
    CHECK(waves >= 6.0 && waves <= 12.0);
    CHECK(eyeClear);
}

TEST(meso_tromba_toca_terra_e_vira_tornado) {
    MesoscaleWeather m(JW(), 11);
    // tromba na baía rasa andando em direção à costa (noroeste)
    const japan::D3 b = JW().regionAnchor(japan::Biome::ShallowBay);
    SevereEvent s; s.type = EventType::Waterspout; s.x = b.x; s.y = b.y; s.vmax = 30.0; s.heading = 3.0 * 3.14159265 / 4.0; s.speed = 9.0; s.lifeH = 3.0;
    s.vortex = BurgersRott::fromVmax(30.0, 25.0, 0.02);
    m.inject(s);
    bool converted = false; double spray = 0;
    for (const auto& e : m.active()) spray = e.sprayHeight;
    for (int k = 0; k < 12 && !converted; ++k) {
        m.step(0.25);
        for (const auto& e : m.active()) converted = converted || (e.type == EventType::Tornado && e.fromLandfall);
        for (const auto& e : m.history()) converted = converted || (e.type == EventType::Tornado && e.fromLandfall);
    }
    std::printf("    colar de spray %.1f m; landfall → tornado: %s\n", spray, converted ? "sim" : "não");
    CHECK(spray >= 35.0 && spray <= 60.0);
    CHECK(converted);
    CHECK(m.stats().landfallConversions >= 1);
}

TEST(meso_30_dias_pelo_menos_3_eventos_severos_em_todas_as_sementes) {
    int minTotal = 1 << 30, maxTotal = 0; double sum = 0;
    int sumT = 0, sumW = 0, sumH = 0;
    constexpr int kSeeds = 8;
    for (int seed = 1; seed <= kSeeds; ++seed) {
        MesoscaleWeather m(JW(), static_cast<std::uint64_t>(seed));
        for (int h = 0; h < 30 * 24; ++h) m.step(1.0);
        const MonthStats& st = m.stats();
        minTotal = std::min(minTotal, st.total()); maxTotal = std::max(maxTotal, st.total()); sum += st.total();
        sumT += st.tornadoes; sumW += st.waterspouts; sumH += st.hurricanes;
        // todos os eventos nasceram em ambiente fisicamente coerente
        for (const auto& e : m.history()) {
            if (e.type == EventType::Tornado && !e.fromLandfall) { CHECK(e.maxCape > 2400.0 && e.maxSrh > 250.0); CHECK(e.vmax >= 44.0 && e.vmax <= 92.0); }
            if (e.type == EventType::Waterspout) { CHECK(e.deltaTWaterAir > 12.0); CHECK(e.sprayHeight >= 35.0 && e.sprayHeight <= 60.0); }
        }
    }
    std::printf("    30 dias × %d sementes: eventos por mês mín %d, máx %d, média %.1f (tornados %d, trombas %d, furacões %d)\n",
                kSeeds, minTotal, maxTotal, sum / kSeeds, sumT, sumW, sumH);
    CHECK(minTotal >= 3);
    CHECK(maxTotal <= 8);
    CHECK(sumT > 0 && sumW > 0 && sumH > 0);   // os três tipos ocorrem
}

TEST(meso_relampagos_poisson_price_rind_descargas_e_posicao) {
    // taxas de Price & Rind (1992): supercélula de 15 km → ~20 flashes/min; congestus marinho de 7 km → < 0,1/min
    SevereEvent t; t.id = 3; t.type = EventType::Tornado; t.x = 800e3; t.y = 700e3; t.maxCape = 2500; t.heading = 0.6;
    CHECK_NEAR(stormCloudTopKm(t), 15.0, 1e-9);
    CHECK_NEAR(stormLightningRate(t), 3.44e-5 * std::pow(15.0, 4.9), 1e-9);
    CHECK(stormLightningRate(t) > 10.0 && stormLightningRate(t) < 40.0);
    SevereEvent w; w.id = 4; w.type = EventType::Waterspout; w.x = 800e3; w.y = 700e3;
    CHECK(stormLightningRate(w) < 0.1);
    SevereEvent h; h.id = 5; h.type = EventType::Hurricane; h.x = 900e3; h.y = 300e3; h.rmax = 30e3; h.outerRadius = 200e3;
    CHECK(stormLightningRate(h) > 0.5 && stormLightningRate(h) < 10.0);   // furacões têm poucos relâmpagos (oceano)

    // sem tempestade: escuridão
    CHECK(lightningAt({}, 12.3, 0, 0).intensity == 0.0);
    // conta flashes (subidas de intensidade a partir de ~0) em 1 h de tela a 100 Hz: média = taxa × 60 ± 15 %
    const std::vector<SevereEvent> act{t};
    int flashes = 0, cg = 0, multi = 0; double prev = 0, peak = 0; int lastStroke = 0; double maxR = 0, minR = 1e18;
    for (int k = 0; k < 360000; ++k) {
        const double ts = k * 0.01;
        const LightningFlash f = lightningAt(act, ts, t.x + 4e3, t.y, 99);
        if (f.intensity > 0.05 && prev <= 0.05 && f.stroke == 0) {
            ++flashes; if (f.cloudToGround) ++cg;
            const double r = std::hypot(f.x - t.x, f.y - t.y); maxR = std::max(maxR, r); minR = std::min(minR, r);
        }
        if (f.stroke > lastStroke && f.stroke >= 1) ++multi;
        lastStroke = f.stroke;
        prev = f.intensity; peak = std::max(peak, f.intensity);
    }
    CHECK(peak > 0.5 && peak <= 2.0 + 1e-9);
    const double expected = stormLightningRate(t) * 60.0;
    std::printf("    relâmpagos: %d flashes/h (esperado %.0f), %d nuvem-solo, %d descargas de retorno extras, r = %.1f–%.1f km\n",
                flashes, expected, cg, multi, minR / 1000, maxR / 1000);
    CHECK(std::abs(flashes - expected) < 0.15 * expected);
    CHECK(cg > 0.12 * flashes && cg < 0.40 * flashes);
    CHECK(multi > 0);                                     // descargas de retorno múltiplas (40–80 ms)
    CHECK(minR >= 2e3 - 1 && maxR <= 15e3 + 1);           // flanco da supercélula
    // determinismo e decaimento (≈ 35 ms por descarga)
    const LightningFlash a = lightningAt(act, 1234.567, 0, 0, 7), b = lightningAt(act, 1234.567, 0, 0, 7);
    CHECK(a.intensity == b.intensity && a.x == b.x);
    // tempestade longe demais (> 120 km) não ilumina
    CHECK(lightningAt(act, 50.0, t.x + 500e3, t.y).ratePerMin == 0.0);
}
