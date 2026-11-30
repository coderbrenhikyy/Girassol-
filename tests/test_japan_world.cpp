// Projeto Girassol — testes do mundo continental (GirassolJapanWorldScale.hpp).
#include "girassol/GirassolJapanWorldScale.hpp"
#include "test_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

using namespace girassol::japan;

static const JapanWorld& W() { static const JapanWorld w(20260101ULL); return w; }

TEST(japan_area_da_ilha_aprox_378000_km2) {
    const double a512 = W().landAreaKm2(512), a1024 = W().landAreaKm2(1024);
    std::printf("    área terrestre: %.0f km² (grade 512) · %.0f km² (grade 1024) · alvo %.0f km²\n", a512, a1024, kTargetLandKm2);
    CHECK(std::fabs(a1024 - kTargetLandKm2) / kTargetLandKm2 < 0.03);
    CHECK(std::fabs(a512 - a1024) / a1024 < 0.03);   // convergência da integração
}

TEST(japan_extensao_ao_longo_do_arco_aprox_1450_km) {
    // eixo principal (PCA) das células de terra e extensão ao longo dele
    constexpr int G = 400; const double cell = kDomainM / G;
    double sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0; int n = 0;
    std::vector<std::pair<double, double>> pts;
    for (int j = 0; j < G; ++j) for (int i = 0; i < G; ++i) {
        const double x = (i + 0.5) * cell, y = (j + 0.5) * cell;
        if (W().elevation(x, y, 4000.0) > 0) { pts.push_back({x, y}); sx += x; sy += y; ++n; }
    }
    const double mx = sx / n, my = sy / n;
    for (auto& p : pts) { const double dx = p.first - mx, dy = p.second - my; sxx += dx * dx; syy += dy * dy; sxy += dx * dy; }
    const double ang = 0.5 * std::atan2(2 * sxy, sxx - syy), ux = std::cos(ang), uy = std::sin(ang);
    std::vector<double> proj; for (auto& p : pts) proj.push_back((p.first - mx) * ux + (p.second - my) * uy);
    std::sort(proj.begin(), proj.end());
    // extensão da ilha principal: percentis 0,2–99,8 (ilhotas isoladas não inflam o comprimento)
    const double len = (proj[static_cast<std::size_t>(proj.size() * 0.998)] - proj[static_cast<std::size_t>(proj.size() * 0.002)]) / 1000.0;
    const double width = static_cast<double>(n) * (cell / 1000.0) * (cell / 1000.0) / len;
    std::printf("    extensão ao longo do arco: %.0f km · largura média: %.0f km\n", len, width);
    CHECK(len > 1300.0 && len < 1600.0);
    CHECK(width > 200.0 && width < 380.0);
}

TEST(japan_pico_3776_m_encostas_escarpadas_e_lagos) {
    const D3 f = W().peakLocation();
    double best = -1e9;
    for (int k = 0; k < 2000; ++k) {   // borda da cratera (raio 400 m) é o máximo
        const double a = 6.283185307 * k / 2000.0;
        best = std::max(best, W().elevation(f.x + std::cos(a) * 400.0, f.y + std::sin(a) * 400.0));
    }
    CHECK_NEAR(best, kPeakM, 1.0);
    // nenhum ponto da cordilheira passa do pico (varredura grossa da ilha)
    double gmax = -1e9;
    for (int j = 0; j < 300; ++j) for (int i = 0; i < 300; ++i) gmax = std::max(gmax, W().elevation((i + 0.5) * kDomainM / 300, (j + 0.5) * kDomainM / 300, 3000.0));
    CHECK(gmax <= kPeakM + 1e-6);
    // existem encostas acima de 38° (paredões/tálus) na região alpina
    const D3 a = W().regionAnchor(Biome::Alpine);
    double steep = 0;
    for (int j = -40; j <= 40; ++j) for (int i = -40; i <= 40; ++i) steep = std::max(steep, W().slopeDeg(a.x + i * 1500.0, a.y + j * 1500.0, 40.0));
    std::printf("    declividade máxima perto da cordilheira: %.1f°\n", steep);
    CHECK(steep > 38.0);
    CHECK(W().lakes().size() >= 4);
    for (const auto& L : W().lakes()) {
        CHECK(W().elevation(L.x, L.y) < L.surface - 1.0);                 // há água sobre o fundo
        CHECK(W().elevation(L.x + L.radius * 1.29, L.y) > L.surface);      // a borda contém a água
        CHECK(std::isfinite(W().waterSurface(L.x, L.y)));
        // margem natural: logo depois da linha d'água há praia baixa e nenhum paredão (declive < 20° até 250 m)
        double worst = 0;
        for (int k = 0; k < 36; ++k) {
            const double ang = 6.283185307 * k / 36.0;
            const double xs = L.x + std::cos(ang) * (L.radius + 15.0), ys = L.y + std::sin(ang) * (L.radius + 15.0);
            CHECK(W().elevation(xs, ys) - L.surface < 2.0);
            CHECK(W().elevation(xs, ys) > L.surface);
            for (double d = 5.0; d < 250.0; d += 10.0) worst = std::max(worst, W().slopeDeg(L.x + std::cos(ang) * (L.radius + d), L.y + std::sin(ang) * (L.radius + d), 4.0));
        }
        CHECK(worst < 20.0);
    }
}

TEST(japan_quatro_regioes_climaticas_presentes) {
    std::map<Biome, int> count;
    constexpr int G = 220;
    for (int j = 0; j < G; ++j) for (int i = 0; i < G; ++i) count[W().sample((i + 0.5) * kDomainM / G, (j + 0.5) * kDomainM / G, 3000.0).biome]++;
    for (auto [b, c] : count) std::printf("    %-30s %5d células\n", biomeName(b), c);
    CHECK(count[Biome::Alpine] > 20);
    CHECK(count[Biome::CorridorPlain] > 60);
    CHECK(count[Biome::ShallowBay] > 40);
    CHECK(count[Biome::SouthTropicalSea] > 2000);
    // baía rasa: profundidade 0,5–25 m e água quente (ΔT ar-água favorece trombas)
    const D3 b = W().regionAnchor(Biome::ShallowBay);
    CHECK(b.z < -0.5 && b.z > -25.0);
    // bacia sul: SST 28,5–31,5 °C
    for (double x : {300e3, 800e3, 1300e3}) { const double s = W().sstC(x, 200e3); CHECK(s >= 28.5 && s <= 31.5); }
    CHECK(W().sstC(800e3, 1500e3) < 20.0);
}

TEST(japan_rte_double_para_float_sem_tremor_a_1450_km) {
    const D3 cam{1450e3 + 0.3, 1100e3 + 0.7, 812.25};
    const D3 vtx{cam.x + 10.123456, cam.y - 3.987654, cam.z + 1.5};
    const Rte rte{cam};
    double errRte = 0, errNaive = 0;
    for (int k = 0; k < 2000; ++k) {   // pior caso sobre vértices e posições de câmera a ~1.450 km da origem
        const D3 c{cam.x + k * 0.0137, cam.y - k * 0.0071, cam.z};
        const D3 v{c.x + 10.123456 + k * 0.031, c.y - 3.987654 + k * 0.017, c.z + 1.5};
        const F3 r = Rte{c}.rel(v);
        errRte = std::max(errRte, std::fabs(static_cast<double>(r.x) - (v.x - c.x)) + std::fabs(static_cast<double>(r.y) - (v.y - c.y)));
        // ingênuo: posição e câmera convertidas separadamente para float e subtraídas na GPU
        const float fx = static_cast<float>(v.x) - static_cast<float>(c.x), fy = static_cast<float>(v.y) - static_cast<float>(c.y);
        errNaive = std::max(errNaive, std::fabs(static_cast<double>(fx) - (v.x - c.x)) + std::fabs(static_cast<double>(fy) - (v.y - c.y)));
    }
    std::printf("    erro RTE: %.2e m · erro float32 ingênuo: %.3f m\n", errRte, errNaive);
    CHECK(errRte < 1e-5);
    CHECK(errNaive > 0.05);   // ulp do float32 a 1.450 km = 0,125 m: é o tremor que o RTE elimina
    // movimento contínuo de 1 cm da câmera: o vértice relativo se move 1 cm (sem degraus de 0,125 m)
    Rte r2{cam}; r2.camera.x += 0.01;
    CHECK_NEAR(static_cast<double>(rte.rel(vtx).x - r2.rel(vtx).x), 0.01, 1e-5);
}

TEST(japan_cdlod_16_niveis_cobertura_exata_e_restrita) {
    CHECK_NEAR(kRootNodeM, 1048576.0, 1e-6);
    CHECK_NEAR(kRootNodeM / kNodeGrid, 16384.0, 1e-9);                            // nível 0: 16,4 km entre vértices
    CHECK_NEAR(kRootNodeM / double(1u << (kLodLevels - 1)) / kNodeGrid, 0.5, 1e-12); // nível 15: 0,5 m
    for (const D3 cam : {D3{800e3, 800e3, 1200.0}, D3{1450e3, 1100e3, 30.0}, D3{120e3, 60e3, 9000.0}, W().regionAnchor(Biome::Alpine)}) {
        D3 c = cam; c.z = std::max(c.z, W().elevation(c.x, c.y, 10.0) + 2.0);
        LodSettings st; st.maxLevel = 15; st.maxNodes = 4000;
        const auto nodes = selectLod(c, st);
        double area = 0; int finest = 0;
        for (const auto& n : nodes) { area += n.size * n.size; finest = std::max(finest, n.level); }
        CHECK_NEAR(area / (9.0 * kRootNodeM * kRootNodeM), 1.0, 1e-9);    // cobre as raízes exatamente (sem buracos/sobreposição)
        const bool low = c.z - W().elevation(c.x, c.y, 10.0) < 100.0;
        if (low) CHECK(finest == 15);                                      // 0,5 m junto à câmera (perto do solo)
        else CHECK(finest >= 9);                                           // câmera alta: detalhe limitado pela distância
        CHECK(nodes.size() < 4000);
        // restrição: vizinhos (que compartilham aresta) diferem no máximo 1 nível
        int worst = 0;
        for (const auto& a : nodes) for (const auto& b : nodes) {
            const double dx = std::fabs(a.cx - b.cx), dy = std::fabs(a.cy - b.cy), hs = 0.5 * (a.size + b.size);
            const bool touch = (std::fabs(dx - hs) < 1e-6 && dy < hs - 1e-6) || (std::fabs(dy - hs) < 1e-6 && dx < hs - 1e-6);
            if (touch) worst = std::max(worst, std::abs(a.level - b.level));
        }
        CHECK(worst <= 1);
        // o nó que contém a câmera é do nível mais fino
        if (low) for (const auto& n : nodes) if (std::fabs(c.x - n.cx) <= n.size / 2 && std::fabs(c.y - n.cy) <= n.size / 2) CHECK(n.level == 15);
        std::printf("    câmera (%.0f, %.0f, %.0f m): %zu nós, nível máx. %d\n", c.x / 1000, c.y / 1000, c.z, nodes.size(), finest);
    }
    // perfil de hardware limita a profundidade
    LodSettings low; low.maxLevel = 11;
    for (const auto& n : selectLod({800e3, 800e3, 500}, low)) CHECK(n.level <= 11);
}

TEST(japan_determinismo_e_continuidade_entre_niveis_de_detalhe) {
    const JapanWorld w2(20260101ULL);
    CHECK(w2.elevation(612345.6, 734567.8) == W().elevation(612345.6, 734567.8));
    CHECK(w2.seaLevelOffset() == W().seaLevelOffset());
    // cortar oitavas finas (LOD) muda pouco a elevação: as diferenças crescem com a escala do corte
    const D3 a = W().regionAnchor(Biome::ForestHills);
    double d1 = 0, d2 = 0;
    for (int k = 0; k < 200; ++k) {
        const double x = a.x + k * 913.0, y = a.y - k * 517.0;
        const double full = W().elevation(x, y, 0.0);
        d1 = std::max(d1, std::fabs(full - W().elevation(x, y, 8.0)));
        d2 = std::max(d2, std::fabs(full - W().elevation(x, y, 2000.0)));
    }
    std::printf("    |Δh| máx: corte 8 m = %.2f m · corte 2 km = %.1f m\n", d1, d2);
    CHECK(d1 < 15.0);
    CHECK(d1 <= d2);
}
