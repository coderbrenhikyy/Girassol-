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
        for (std::size_t i = 0; i < 64u * 64u; ++i) { nz += std::abs(t.detail[i * 4] - 128) + std::abs(t.detail[i * 4 + 1] - 128); rough += t.detail[i * 4 + 3]; }
        CHECK(nz / (64.0 * 64.0) < 90.0);
        CHECK(rough / (64.0 * 64.0) > 170.0);
        CHECK(synthesizeSurface(kind, 64).albedo == t.albedo);
    }
}
