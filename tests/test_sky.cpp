// Projeto Girassol — testes do modelo de céu procedural (sky.cpp): posição solar, cores, noite, cubemaps.
#include "girassol/graphics.hpp"
#include "test_util.hpp"

#include <cmath>

using namespace girassol::gfx;

static float lum(const SkySample& s) { return 0.2126f * s.r + 0.7152f * s.g + 0.0722f * s.b; }

TEST(sky_sol_meio_dia_alto_e_meia_noite_abaixo_do_horizonte) {
    const SunState noon = sunForHour(12.0, 15.0, -22.9, 0.0f);
    CHECK(noon.elevation > 0.95f);
    CHECK(!noon.moon);
    CHECK(noon.lux > 100000.0f);
    const SunState night = sunForHour(0.0, 15.0, -22.9, 0.0f);
    CHECK(night.elevation < -0.5f);
    CHECK(night.moon);
    CHECK(night.dir.y > 0.0f || night.dir.y < 0.0f);   // direção finita
    CHECK(night.lux < 3000.0f);
    CHECK(night.b > night.r);   // luar azulado
}

TEST(sky_azimute_leste_de_manha_e_oeste_a_tarde) {
    const SunState am = sunForHour(8.0, 15.0, -22.9, 0.0f);
    const SunState pm = sunForHour(16.0, 15.0, -22.9, 0.0f);
    CHECK(am.dir.x > 0.2f);    // x+ = leste
    CHECK(pm.dir.x < -0.2f);
    CHECK(am.elevation > 0.0f && pm.elevation > 0.0f);
}

TEST(sky_dia_azul_noite_escura_e_nuvens_cinza) {
    const SunState noon = sunForHour(12.0, 15.0, -22.9, 0.0f), night = sunForHour(0.0, 15.0, -22.9, 0.0f);
    const Vec3f up{0.0f, 0.5f, 0.8660254f};   // 30° acima do horizonte, longe do sol (no zênite o disco solar domina)
    const SkySample d = skyRadiance(up, noon, 0.0f, 0.3f), n = skyRadiance(up, night, 0.0f, 0.3f);
    CHECK(d.b > d.r * 2.0f);          // zênite azul
    CHECK(lum(d) > 20.0f * lum(n));    // dia muito mais claro que a noite
    CHECK(lum(n) < 0.05f);
    const SkySample cl = skyRadiance(up, noon, 1.0f, 0.3f);
    CHECK(std::fabs(cl.b - cl.r) < std::fabs(d.b - d.r));   // encoberto: menos saturado
    const SunState cloudy = sunForHour(12.0, 15.0, -22.9, 1.0f);
    CHECK(cloudy.lux < 0.35f * noon.lux);
}

TEST(sky_crepusculo_aquece_o_horizonte_e_sol_laranja) {
    const SunState dusk = sunForHour(17.8, 15.0, -22.9, 0.0f), noon = sunForHour(12.0, 15.0, -22.9, 0.0f);
    CHECK(dusk.elevation < 0.25f && dusk.elevation > -0.1f);
    CHECK(dusk.g < noon.g && dusk.b < noon.b);   // luz mais quente
    const SkySample hz = skyHorizon(dusk, 0.0f, 0.3f);
    const SkySample hn = skyHorizon(noon, 0.0f, 0.3f);
    CHECK(hz.r / hz.b > 1.15f * (hn.r / hn.b));   // horizonte mais quente que ao meio-dia
}

TEST(sky_cubemaps_finitos_e_irradiancia_maior_para_cima_ao_meio_dia) {
    const SunState noon = sunForHour(12.0, 15.0, -22.9, 0.2f);
    for (bool irr : {false, true}) {
        const auto v = skyCubemap(irr ? 16 : 32, noon, 0.2f, 0.5f, irr);
        CHECK(v.size() == static_cast<std::size_t>(6 * (irr ? 16 : 32) * (irr ? 16 : 32) * 3));
        bool ok = true;
        for (float x : v) ok = ok && std::isfinite(x) && x >= 0.0f;
        CHECK(ok);
    }
    const auto E = skyCubemap(16, noon, 0.2f, 0.5f, true);
    auto faceMean = [&](int face) { double s = 0; const int n = 16 * 16; for (int i = 0; i < n * 3; ++i) s += E[static_cast<std::size_t>(face * n * 3 + i)]; return s / (n * 3); };
    CHECK(faceMean(2) > 1.5 * faceMean(3));   // +Y (céu) mais iluminado que −Y (chão)
}

TEST(sky_determinismo_mesma_entrada_mesma_saida) {
    const SunState s = sunForHour(9.3, 100.0, -22.9, 0.4f);
    const auto a = skyCubemap(16, s, 0.4f, 0.7f, false), b = skyCubemap(16, s, 0.4f, 0.7f, false);
    CHECK(a == b);
}

// ───── texturas procedurais (proctex.cpp)
#include "girassol/proctex.hpp"
TEST(proctex_rocha_e_casca_periodicas_validas_e_deterministicas) {
    for (auto kind : {ProcSurface::Rock, ProcSurface::Bark}) {
        const ProcTexture t = synthesizeSurface(kind, 64);
        CHECK(t.res == 64 && t.albedo.size() == 64u * 64u * 4u && t.detail.size() == t.albedo.size());
        // periodicidade: a diferença média através da borda (x=63→0 e y=63→0) é da mesma ordem que entre vizinhos internos
        double edge = 0, inner = 0;
        for (std::uint32_t k = 0; k < 64; ++k) {
            edge += std::abs(t.albedo[(k * 64 + 0) * 4 + 3] - t.albedo[(k * 64 + 63) * 4 + 3]);
            edge += std::abs(t.albedo[(0 * 64 + k) * 4 + 3] - t.albedo[(63 * 64 + k) * 4 + 3]);
            inner += std::abs(t.albedo[(k * 64 + 31) * 4 + 3] - t.albedo[(k * 64 + 32) * 4 + 3]);
            inner += std::abs(t.albedo[(31 * 64 + k) * 4 + 3] - t.albedo[(32 * 64 + k) * 4 + 3]);
        }
        CHECK_MSG(edge < 2.0 * inner + 64.0, "borda " + std::to_string(edge) + " interno " + std::to_string(inner));
        // normal tangente: perto do plano em média; rugosidade alta (rocha/casca não são brilhantes)
        double nz = 0, rough = 0;
        const ProcTexture tr = synthesizeSurface(kind, 256);   // resolução próxima da usada (o relevo por pixel cai com a resolução)
        for (std::size_t i = 0; i < 256u * 256u; ++i) nz += std::abs(tr.detail[i * 4] - 128) + std::abs(tr.detail[i * 4 + 1] - 128);
        for (std::size_t i = 0; i < 64u * 64u; ++i) rough += t.detail[i * 4 + 3];
        CHECK(nz / (256.0 * 256.0) < 70.0);
        CHECK(rough / (64.0 * 64.0) > 170.0);
        CHECK(synthesizeSurface(kind, 64).albedo == t.albedo);
    }
}

TEST(proctex_worley_celular_fraturas_nitidas) {
    // F1 ≤ F2, periodicidade exata e distâncias limitadas (pontos em todas as células)
    double maxF1 = 0;
    for (int k = 0; k < 400; ++k) {
        const float u = static_cast<float>(k % 20) / 20.0f + 0.013f, v = static_cast<float>(k / 20) / 20.0f + 0.007f;
        const Worley a = tileWorley(u, v, 8, 1), b = tileWorley(u + 1.0f, v - 1.0f, 8, 1);
        CHECK(a.f1 <= a.f2 + 1e-6f);
        CHECK(std::fabs(a.f1 - b.f1) < 1e-3f && std::fabs(a.f2 - b.f2) < 1e-3f);
        maxF1 = std::max(maxF1, static_cast<double>(a.f1));
    }
    CHECK(maxF1 < 1.5);
    // rocha: fissuras nítidas — saltos de altura grandes entre vizinhos (bordas duras), ausentes num fBm suave
    const ProcTexture r = synthesizeSurface(ProcSurface::Rock, 256);
    int sharp = 0;
    for (std::uint32_t y = 0; y < 256; ++y) for (std::uint32_t x = 1; x < 256; ++x)
        if (std::abs(r.albedo[(y * 256 + x) * 4 + 3] - r.albedo[(y * 256 + x - 1) * 4 + 3]) > 24) ++sharp;
    std::printf("    rocha: %d bordas nítidas (fissuras celulares)\n", sharp);
    CHECK(sharp > 500 && sharp < 20000);   // fissuras são linhas: no máximo ~30 % dos pixels de borda
}

TEST(agua_beer_lambert_raso_visivel_fundo_azul_marinho) {
    // caminho de ida e volta oblíquo = 1,6 × profundidade (como no shader)
    const SkySample raso = waterTransmittance(1.6 * 1.0), medio = waterTransmittance(1.6 * 8.0), fundo = waterTransmittance(1.6 * 30.0);
    CHECK(raso.g > 0.85f && raso.b > 0.9f);            // 1 m: areia e seixos visíveis
    CHECK(raso.r < raso.g && raso.g < raso.b);          // o vermelho some primeiro
    CHECK(medio.g > medio.r * 5.0f);                    // 2–15 m: verde-esmeralda/turquesa
    CHECK(fundo.r < 1e-6f && fundo.g < 0.06f && fundo.b > 0.2f);   // > 25 m: só azul atravessa (azul-marinho)
    for (double d = 0.0; d < 40.0; d += 0.5) { const SkySample a = waterTransmittance(d), b = waterTransmittance(d + 0.5); CHECK(b.r <= a.r && b.g <= a.g && b.b <= a.b); }
}

TEST(perfis_4_8_12_gb_conforme_especificacao) {
    const ContinentalTier a = continentalTierForRam(4.0), b = continentalTierForRam(8.0), c = continentalTierForRam(16.0);
    CHECK(a.instanceBudget == 65000 && a.volumetricSteps == 28 && a.pomSteps == 6 && a.shadowMapSize == 1024 && a.shadowCascades == 2 && !a.ssr);
    CHECK(std::fabs(a.dynResMin - 0.60f) < 1e-6f && std::fabs(a.dynResMax - 0.85f) < 1e-6f);
    // aquecido: o SSR desliga (resolução dinâmica e SSR são exclusivos no backend)
    CHECK(!continentalTierForRam(8.0, true).ssr && continentalTierForRam(8.0, false).ssr);
    CHECK(!a.taa && b.taa && c.taa && b.contactShadows && c.contactShadows && !a.contactShadows);
    CHECK(b.instanceBudget == 260000 && b.volumetricSteps == 56 && b.pomSteps == 16 && b.shadowMapSize == 2048 && b.shadowCascades == 3 && b.ssr && b.gtao);
    CHECK(c.instanceBudget == 850000 && c.volumetricSteps == 96 && c.pomSteps == 32 && c.shadowMapSize == 4096 && c.shadowCascades == 4 && c.contactShadows);
    CHECK(a.maxNodes < b.maxNodes && b.maxNodes < c.maxNodes);
    const ContinentalTier hot = continentalTierForRam(16.0, true);
    CHECK(hot.volumetricSteps < c.volumetricSteps && hot.instanceBudget < c.instanceBudget);
}

// ───── céu real (efemérides): estrelas, Via Láctea, Lua
#include "girassol/GirassolAstronomy.hpp"
#include <chrono>
TEST(ceu_real_estrelas_via_lactea_e_luar_por_fase) {
    using namespace girassol;
    // Rio, noite de inverno (15/07/2026, 01h local = 04h UT): centro galáctico alto no céu
    const double jd = astro::julianDay(2026, 7, 15.0 + 4.0 / 24.0);
    const SkyAstro a = buildSkyAstro(jd, -22.9, -43.2, false);
    const astro::Hz gc = astro::horizontal(astro::precessFromJ2000(266.405, -28.936, jd), jd, -22.9, -43.2, false);
    const astro::V3 d = astro::dirFromHz(gc.az, gc.alt, false);
    const float* M = a.toGalactic;
    const double gx = M[0] * d.x + M[1] * d.y + M[2] * d.z, gy = M[3] * d.x + M[4] * d.y + M[5] * d.z, gz = M[6] * d.x + M[7] * d.y + M[8] * d.z;
    const double l = std::atan2(gy, gx) * 57.2957795, b = std::asin(gz) * 57.2957795;
    std::printf("    centro galáctico a %.1f° de altura → (l, b) = (%.2f°, %.2f°) · %zu pontos visíveis · mag. limite %.1f\n", gc.alt, l, b, a.points.size(), a.limitingMag);
    CHECK(gc.alt > 50.0);
    CHECK(std::fabs(l) < 1.0 && std::fabs(b) < 1.0);
    CHECK(a.points.size() > 300u);
    // ao meio-dia quase nada aparece (só Vênus/Júpiter, se estiverem no céu)
    CHECK(buildSkyAstro(jd + 0.5, -22.9, -43.2, false).points.size() < 6u);
    // luar: lua cheia alta ilumina muito mais que um quarto; lua nova/abaixo do horizonte deixa só a luz das estrelas
    const SunState cheia = sunMoonLight(astro::julianDay(2024, 1, 26.0 + 3.0 / 24.0), -22.9, -43.2, 0.0f, false);   // ~meia-noite local após a cheia
    const SunState nova = sunMoonLight(astro::julianDay(2024, 1, 11.0 + 3.0 / 24.0), -22.9, -43.2, 0.0f, false);
    std::printf("    luar: cheia %.0f (lua a %.0f°) · nova %.0f (escala noturna do app)\n", cheia.lux, cheia.moonAltDeg, nova.lux);
    CHECK(cheia.moon && cheia.moonAltDeg > 30.0f && cheia.lux > 1000.0f);
    CHECK(nova.lux < 30.0f);
    // custo do cubemap noturno de 256² com estrelas e Via Láctea
    const auto t0 = std::chrono::steady_clock::now();
    const auto cube = skyCubemap(256, sunMoonLight(jd, -22.9, -43.2, 0.2f, false), 0.2f, 0.6f, false, &a);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    double mx = 0; for (float v : cube) mx = std::max(mx, static_cast<double>(v));
    std::printf("    cubemap 6×256² noturno: %.0f ms, pico %.2f\n", ms, mx);
    CHECK(cube.size() == 6u * 256u * 256u * 3u);
    CHECK(mx > 0.1);   // estrelas brilhantes visíveis (espalhadas nos texels)
    // Via Láctea: com estrelas como sprites, o cubemap ainda leva a faixa difusa — mais clara no centro galáctico que no polo
    SkyAstro semPontos = a; semPontos.splatPoints = false;
    const SunState noite = sunMoonLight(jd, -22.9, -43.2, 0.0f, false);
    const auto c0 = skyCubemap(64, noite, 0.0f, 0.5f, false, nullptr), c1 = skyCubemap(64, noite, 0.0f, 0.5f, false, &semPontos);
    double ganho = 0; for (std::size_t i = 0; i < c0.size(); ++i) ganho = std::max(ganho, static_cast<double>(c1[i] - c0[i]));
    std::printf("    Via Láctea no cubemap: acréscimo máximo %.4f (céu noturno de fundo ~0,005–0,02)\n", ganho);
    CHECK(ganho > 0.01 && ganho < 0.2);
}
