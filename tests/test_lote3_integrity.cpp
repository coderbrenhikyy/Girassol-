// Projeto Girassol v3.1.0 — Lote 3: integridade e controle
// TLV + CRC32 (T19), portão MB-v1.0 Hoeffding/KL (T20), térmico RC (T21), plano gráfico por RAM/térmico (T22),
// GiraSuperResolution sem ringing (T23) e GiraFrameGen.
#include "girassol/graphics.hpp"
#include "girassol/mbv1.hpp"
#include "girassol/memory_tier_manager.hpp"
#include "girassol/omega.hpp"
#include "girassol/tlv.hpp"
#include "test_util.hpp"

#include <cstring>

using namespace girassol;

// ───────────── TLV + CRC32 ─────────────
TEST(tlv_crc32_valor_de_verificacao) {
    const char* s = "123456789";
    CHECK(tlv::crc32(reinterpret_cast<const std::uint8_t*>(s), 9) == 0xCBF43926u);
    CHECK(tlv::crc32(nullptr, 0) == 0u);
    // incremental == de uma vez
    const auto a = tlv::crc32(reinterpret_cast<const std::uint8_t*>(s), 4);
    CHECK(tlv::crc32(reinterpret_cast<const std::uint8_t*>(s) + 4, 5, a) == 0xCBF43926u);
}

namespace {
tlv::Bytes smallFile() {
    std::vector<tlv::Record> recs;
    for (int r = 0; r < 3; ++r) {
        tlv::Writer w;
        w.u32(0xA5A5A5A5u + static_cast<std::uint32_t>(r)); w.f64(3.14159 * r); w.str("Girassol registro " + std::to_string(r));
        for (int k = 0; k < 40; ++k) w.u8(static_cast<std::uint8_t>(k * 7 + r));
        recs.push_back({static_cast<std::uint16_t>(10 + r), w.take()});
    }
    return tlv::encodeFile(recs);
}
} // namespace

TEST(tlv_roundtrip_e_deteccao_de_bits_rajadas_truncamento) {
    const auto f = smallFile();
    std::string err;
    const auto ok = tlv::decodeFile(f, &err);
    CHECK_MSG(ok.has_value(), err);
    if (ok) {
        CHECK(ok->size() == 3);
        CHECK(tlv::encodeFile(*ok) == f);   // determinismo byte a byte
        tlv::Reader rd((*ok)[1].payload.data(), (*ok)[1].payload.size());
        CHECK(rd.u32() == 0xA5A5A5A6u); CHECK_NEAR(rd.f64(), 3.14159, 0); CHECK(rd.str() == "Girassol registro 1");
    }
    // Todo erro de 1 bit é detectado (T19a).
    int missed = 0;
    for (std::size_t i = 0; i < f.size() * 8; ++i) {
        auto g = f; g[i / 8] ^= static_cast<std::uint8_t>(1u << (i % 8));
        if (tlv::decodeFile(g, nullptr)) ++missed;
    }
    CHECK_MSG(missed == 0, std::to_string(missed));
    // Toda rajada de comprimento ≤ 32 bits é detectada (T19b).
    Rng rng(19); missed = 0;
    for (std::size_t start = 0; start + 32 < f.size() * 8; start += 3) {
        const int len = 1 + static_cast<int>(rng.below(32));
        auto g = f;
        for (int b = 0; b < len; ++b) {
            const bool flip = b == 0 || b == len - 1 || rng.below(2) == 1;   // extremos sempre invertidos
            if (flip) { const std::size_t bit = start + static_cast<std::size_t>(b); g[bit / 8] ^= static_cast<std::uint8_t>(1u << (bit % 8)); }
        }
        if (tlv::decodeFile(g, nullptr)) ++missed;
    }
    CHECK_MSG(missed == 0, std::to_string(missed));
    // Truncamento em qualquer ponto é rejeitado sem leitura fora do buffer (ASan).
    for (std::size_t n = 0; n < f.size(); ++n) { tlv::Bytes g(f.begin(), f.begin() + static_cast<std::ptrdiff_t>(n)); CHECK(!tlv::decodeFile(g, nullptr)); }
    // Fuzz de bytes aleatórios: nunca falha de memória, nunca aceita lixo.
    for (int t = 0; t < 2000; ++t) {
        tlv::Bytes g(1 + rng.below(300));
        for (auto& b : g) b = static_cast<std::uint8_t>(rng.below(256));
        if (t % 3 == 0 && g.size() > 6) { g[0] = 'G'; g[1] = 'I'; g[2] = 'R'; g[3] = 'A'; g[4] = 1; g[5] = 0; }
        CHECK(!tlv::decodeFile(g, nullptr));
    }
    // Reader: leitura além do fim marca !ok e devolve zero.
    const std::uint8_t two[2] = {1, 2};
    tlv::Reader r(two, 2); (void)r.u32(); CHECK(!r.ok());
}

TEST(tlv_checkpoint_do_mundo_restaura_estado_e_continua_deterministico) {
    const auto cfg = tu::smallCfg(808, 18);
    World a(cfg);
    for (int t = 0; t < 60; ++t) a.step();
    const auto bytes = tlv::encodeFile(tlv::worldRecords(a));
    std::string err;
    const auto recs = tlv::decodeFile(bytes, &err);
    CHECK_MSG(recs.has_value(), err);
    World b(cfg);
    CHECK_MSG(tlv::applyWorldRecords(b, *recs, &err), err);
    CHECK(b.stateHash() == a.stateHash());
    CHECK(tlv::encodeFile(tlv::worldRecords(b)) == bytes);
    // Geometria diferente é recusada sem alterar o mundo.
    World c(tu::smallCfg(808, 20));
    const auto hc = c.stateHash();
    CHECK(!tlv::applyWorldRecords(c, *recs, &err));
    CHECK(c.stateHash() == hc);
    // Bits aleatórios do checkpoint real: sempre detectados.
    Rng rng(5); int missed = 0;
    for (int k = 0; k < 400; ++k) {
        auto g = bytes; const std::size_t bit = rng.below(static_cast<std::uint32_t>(g.size() * 8));
        g[bit / 8] ^= static_cast<std::uint8_t>(1u << (bit % 8));
        if (tlv::decodeFile(g, nullptr)) ++missed;
    }
    CHECK(missed == 0);
}

TEST(tlv_registros_omega_roundtrip) {
    World w(tu::smallCfg(41, 18));
    omega::GiraV10OmegaEngine om(w);
    for (int t = 0; t < 30; ++t) { for (auto& c : w.cells_) c.precipMmH = t < 10 ? 12.0 : 0.0; om.step(w); }
    const auto recs = om.records();
    CHECK(!recs.empty());
    for (const auto& r : recs) CHECK((r.tag >= tlv::TagOmegaFirst && r.tag < tlv::TagOmegaFirst + 0x100) || (r.tag >= cog::CognitionSystem::kTagFirst && r.tag <= cog::CognitionSystem::kTagLast));
    omega::GiraV10OmegaEngine om2(w);
    CHECK(om2.applyRecords(recs));
    CHECK_NEAR(om2.strata().totalStorageM(), om.strata().totalStorageM(), 1e-12);
    CHECK(om2.milestones().size() == om.milestones().size());
    const auto bytes = tlv::encodeFile(om2.records());
    CHECK(bytes == tlv::encodeFile(recs));
    // Registro truncado ⇒ rejeição atômica (estado anterior preservado).
    auto bad = recs; bad[0].payload.resize(bad[0].payload.size() / 2);
    const double before = om2.strata().totalStorageM();
    CHECK(!om2.applyRecords(bad));
    CHECK_NEAR(om2.strata().totalStorageM(), before, 0.0);
}

// ───────────── MB-v1.0 ─────────────
TEST(mbv1_hoeffding_kl_basicos) {
    CHECK_NEAR(mb::hoeffdingUpper(0, 100, 0.05), std::sqrt(std::log(1 / 0.05) / 200.0), 1e-12);
    CHECK(mb::hoeffdingUpper(5, 100, 0.05) > mb::hoeffdingUpper(50, 1000, 0.05));   // mesma taxa, n maior ⇒ cota menor
    CHECK(mb::hoeffdingUpper(0, 0, 0.05) >= 1.0);
    double s = 0; for (int k = 1; k < 200000; ++k) s += mb::deltaForIndex(0.01, k);
    CHECK_NEAR(s, 0.01, 1e-6);   // Σ 6δ/(π²k²) = δ
    const std::vector<double> p{0.2, 0.3, 0.5}, q{0.25, 0.25, 0.5};
    CHECK(mb::klDivergence(p, q) > 0.0);
    CHECK_NEAR(mb::klDivergence(p, p), 0.0, 1e-9);
    const auto sm = mb::softmax({1.0, 2.0, 3.0}, 1.0);
    CHECK_NEAR(sm[0] + sm[1] + sm[2], 1.0, 1e-12);
    CHECK(sm[2] > sm[1] && sm[1] > sm[0]);
    const auto big = mb::softmax({1000.0, 1001.0}, 1.0);   // estável numericamente
    CHECK_FINITE(big[0]); CHECK_NEAR(big[0] + big[1], 1.0, 1e-12);
}

namespace {
TierPlan plan8() { DeviceProfile d; d.totalRamBytes = 8ULL << 30; d.availRamBytes = 5ULL << 30; d.bigCores = 4; return MemoryTierManager::plan(d); }
}

TEST(mbv1_teorema_t20_monte_carlo_sem_falsas_promocoes) {
    const TierPlan pl = plan8();
    mb::LoraGate gate;
    Rng rng(2020);
    int badPromoted = 0, goodPromoted = 0;
    // 1500 candidatas RUINS (taxa real de FP 8 % > ε = 5 %), avaliadas com n = 2000 sondas cada.
    for (int i = 0; i < 1500; ++i) {
        mb::LoraCandidate c; c.id = "ruim" + std::to_string(i); c.nEval = 2000; c.sizeBytes = 8ULL << 20; c.klMean = 0.05; c.p95LatencyMs = 40; c.energyJPerToken = 0.2;
        int fp = 0; for (int k = 0; k < c.nEval; ++k) if (rng.uniform() < 0.08) ++fp;
        c.falsePositives = fp;
        if (gate.evaluate(c, pl, 10.0).promoted) ++badPromoted;
    }
    CHECK_MSG(badPromoted == 0, std::to_string(badPromoted));
    // Candidatas BOAS (FP real 1 %): devem ser promovidas com alta probabilidade.
    // Após 1500 avaliações δ_k ≈ 6δ/(π²k²) é minúsculo: a linhagem exige mais sondas (n ∝ ln k) — custo do T20.
    for (int i = 0; i < 50; ++i) {
        mb::LoraCandidate c; c.id = "boa" + std::to_string(i); c.nEval = 40000; c.sizeBytes = 8ULL << 20; c.klMean = 0.05; c.p95LatencyMs = 40; c.energyJPerToken = 0.2;
        int fp = 0; for (int k = 0; k < c.nEval; ++k) if (rng.uniform() < 0.01) ++fp;
        c.falsePositives = fp;
        if (gate.evaluate(c, pl, 10.0).promoted) ++goodPromoted;
    }
    CHECK_MSG(goodPromoted >= 45, std::to_string(goodPromoted));
    CHECK(gate.evaluations() == 1550);
    CHECK(static_cast<int>(gate.promoted().size()) == goodPromoted);
}

TEST(mbv1_cada_criterio_rejeita_isoladamente) {
    const TierPlan pl = plan8();
    mb::LoraCandidate base; base.id = "x"; base.nEval = 5000; base.falsePositives = 10; base.sizeBytes = 8ULL << 20; base.klMean = 0.05; base.p95LatencyMs = 40; base.energyJPerToken = 0.2;
    { mb::LoraGate g; const auto d = g.evaluate(base, pl, 10.0); CHECK_MSG(d.promoted, d.json()); }
    { mb::LoraGate g; auto c = base; c.klMean = 0.5; CHECK(!g.evaluate(c, pl, 10.0).promoted); }
    { mb::LoraGate g; auto c = base; c.sizeBytes = pl.llmBudgetBytes + (1ULL << 30); CHECK(!g.evaluate(c, pl, 10.0).promoted); }
    { mb::LoraGate g; auto c = base; c.p95LatencyMs = 500; CHECK(!g.evaluate(c, pl, 10.0).promoted); }
    { mb::LoraGate g; auto c = base; c.energyJPerToken = 3; CHECK(!g.evaluate(c, pl, 10.0).promoted); }
    { mb::LoraGate g; CHECK(!g.evaluate(base, pl, 1.0).promoted); }   // sem folga térmica
    { mb::LoraGate g; auto c = base; c.falsePositives = 400; const auto d = g.evaluate(c, pl, 10.0); CHECK(!d.promoted); CHECK(!d.reasons.empty()); }
    // Sem teto de 4 GB: o limite de tamanho escala com a RAM (12 GB > 8 GB > 4 GB).
    DeviceProfile d4; d4.totalRamBytes = 4ULL << 30; d4.availRamBytes = 2ULL << 30;
    DeviceProfile d12; d12.totalRamBytes = 12ULL << 30; d12.availRamBytes = 8ULL << 30;
    mb::LoraGate g4, g12, g8;
    const auto s4 = g4.evaluate(base, MemoryTierManager::plan(d4), 10).sizeLimit, s8 = g8.evaluate(base, pl, 10).sizeLimit,
               s12 = g12.evaluate(base, MemoryTierManager::plan(d12), 10).sizeLimit;
    CHECK_MSG(s4 <= s8 && s8 < s12, std::to_string(s4) + " " + std::to_string(s8) + " " + std::to_string(s12));
}

TEST(mbv1_termico_t21_potencia_admissivel_respeita_tmax) {
    mb::ThermalScheduler th;
    Rng rng(21);
    for (int k = 0; k < 5000; ++k) {
        const double T = rng.uniform(20.0, 43.9), Ta = rng.uniform(5.0, 40.0), h = rng.uniform(0.5, 120.0);
        const double P = th.allowedPower(T, Ta, h);
        CHECK(P >= 0.0);
        if (P > 0.0) CHECK_MSG(th.predict(T, Ta, P, h) <= th.tMaxC + 1e-9, std::to_string(th.predict(T, Ta, P, h)));
        // solução exata do RC: h→∞ converge a Ta + R·P
        CHECK_NEAR(th.predict(T, Ta, 2.0, 1e6), Ta + th.rThermal * 2.0, 1e-6);
    }
    // Biosfera: fidelidade não cresce com o status térmico; desce imediatamente e sobe com histerese.
    mb::BiosphereController bc; const TierPlan pl = plan8();
    int prev = 99;
    for (int s = 0; s <= 6; ++s) {
        mb::BiosphereController b2; mb::BiosphereInputs in; in.thermalStatus = s; in.socTempC = 30 + 2 * s;
        const auto d = b2.update(in, pl);
        CHECK(d.fidelity <= prev); prev = d.fidelity;
        CHECK(d.fidelity >= 0 && d.fidelity <= 4);
        if (s >= 5) CHECK(!d.llmAllowed);
    }
    mb::BiosphereInputs hot; hot.thermalStatus = 4; hot.socTempC = 46;
    const int lo = bc.update(hot, pl).fidelity;
    mb::BiosphereInputs cool; cool.thermalStatus = 0; cool.socTempC = 30;
    CHECK(bc.update(cool, pl).fidelity <= lo + 1);   // não salta direto ao máximo
    for (int i = 0; i < 60; ++i) (void)bc.update(cool, pl);
    CHECK(bc.fidelity() > lo);
}

// ───────────── Gráficos adaptativos ─────────────
TEST(graficos_t22_monotonia_ram_e_termico_sem_teto_4gb) {
    const auto soc = gfx::detectSoc("qcom", "SM8650", "Qualcomm");
    CHECK(soc.vendor == gfx::SocVendor::Snapdragon);
    CHECK(gfx::detectSoc("s5e9945", "s5e9945", "Samsung").vendor == gfx::SocVendor::Exynos);
    CHECK(gfx::detectSoc("mt6989", "MT6989", "Mediatek").vendor == gfx::SocVendor::MediaTek);
    CHECK(gfx::detectSoc("", "", "").vendor == gfx::SocVendor::Desconhecido);
    auto le = [](const gfx::GraphicsPlan& a, const gfx::GraphicsPlan& b) {   // a ≤ b em todos os campos de qualidade
        return a.renderScale <= b.renderScale + 1e-12 && a.viewDistanceCells <= b.viewDistanceCells && a.particleBudget <= b.particleBudget &&
               a.vegetationDensity <= b.vegetationDensity + 1e-12 && a.shadowMapSize <= b.shadowMapSize && a.msaa <= b.msaa &&
               a.maxLights <= b.maxLights && a.textureBudgetMB <= b.textureBudgetMB && a.targetFps <= b.targetFps;
    };
    int bad = 0;
    for (int g = 1; g < 32; ++g)
        for (int t = 0; t <= 6; ++t) {
            const auto p = gfx::planGraphics(static_cast<std::uint64_t>(g) << 30, soc, t, false, 120);
            const auto pr = gfx::planGraphics(static_cast<std::uint64_t>(g + 1) << 30, soc, t, false, 120);
            if (!le(p, pr)) ++bad;
            if (t < 6) { const auto pt = gfx::planGraphics(static_cast<std::uint64_t>(g) << 30, soc, t + 1, false, 120); if (!le(pt, p)) ++bad; }
            const auto ps = gfx::planGraphics(static_cast<std::uint64_t>(g) << 30, soc, t, true, 120);
            if (!le(ps, p)) ++bad;
            CHECK(p.renderScale > 0.0 && p.renderScale <= 1.0 && p.particleBudget > 0);
        }
    CHECK_MSG(bad == 0, std::to_string(bad));
    const auto p2 = gfx::planGraphics(2ULL << 30, soc, 0, false, 60), p4 = gfx::planGraphics(4ULL << 30, soc, 0, false, 60),
               p8 = gfx::planGraphics(8ULL << 30, soc, 0, false, 60), p12 = gfx::planGraphics(12ULL << 30, soc, 0, false, 60),
               p16 = gfx::planGraphics(16ULL << 30, soc, 0, false, 60);
    CHECK(p2.tierName != p4.tierName && p4.tierName != p8.tierName && p8.tierName != p12.tierName);
    CHECK(p12.textureBudgetMB > p8.textureBudgetMB && p8.textureBudgetMB > p4.textureBudgetMB);   // sem teto de 4 GB
    CHECK(p16.textureBudgetMB >= p12.textureBudgetMB);
    const auto js = gfx::planJson(p12, soc);
    CHECK(js.find("\"tier\"") != std::string::npos || js.find("\"tierName\"") != std::string::npos);
    auto be = gfx::createRenderBackend();
    CHECK(be != nullptr);
    CHECK(be->attach(nullptr, 64, 64));
    be->applyPlan(p8);
    gfx::FrameData fd; fd.side = 4; fd.heights.assign(16, 1.f); fd.biomass.assign(16, 1.f); fd.water.assign(16, 0.f); fd.fire.assign(16, 0.f);
    CHECK(be->render(fd));
    CHECK(be->framesRendered() == 1);
    be->detach();
}

namespace {
gfx::Image pattern(int w, int h, double phase) {
    gfx::Image im(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c)
                im.ref(x, y, c) = static_cast<float>(0.5 + 0.35 * std::sin(0.21 * (x + phase) + 0.9 * c) * std::cos(0.17 * y) + 0.02 * std::sin(0.9 * (x + phase) + 0.5 * y));
    return im;
}
gfx::Image downsample2(const gfx::Image& in) {
    gfx::Image o(in.w / 2, in.h / 2);
    for (int y = 0; y < o.h; ++y) for (int x = 0; x < o.w; ++x) for (int c = 0; c < 3; ++c)
        o.ref(x, y, c) = 0.25f * (in.at(2 * x, 2 * y, c) + in.at(2 * x + 1, 2 * y, c) + in.at(2 * x, 2 * y + 1, c) + in.at(2 * x + 1, 2 * y + 1, c));
    return o;
}
gfx::Image nearest(const gfx::Image& in, int W, int H) {
    gfx::Image o(W, H);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) for (int c = 0; c < 3; ++c) o.ref(x, y, c) = in.at(x * in.w / W, y * in.h / H, c);
    return o;
}
} // namespace

TEST(gira_super_resolution_t23_sem_ringing_e_melhor_que_vizinho) {
    // Imagem constante é ponto fixo.
    const gfx::Image k(16, 12, 0.37f);
    const auto ks = gfx::superResolve(k, 32, 24, 0.8);
    for (float v : ks.px) CHECK_NEAR(v, 0.37, 1e-5);
    const auto hi = pattern(96, 64, 0.0);
    const auto lo = downsample2(hi);
    const auto sr = gfx::superResolve(lo, 96, 64, 0.5);
    const auto nn = nearest(lo, 96, 64);
    CHECK_MSG(gfx::psnr(hi, sr) > gfx::psnr(hi, nn), std::to_string(gfx::psnr(hi, sr)) + " vs " + std::to_string(gfx::psnr(hi, nn)));
    // T23: cada pixel de saída fica no intervalo [mín, máx] da entrada global (sem overshoot/ringing).
    float mn = 1e9f, mx = -1e9f; for (float v : lo.px) { mn = std::min(mn, v); mx = std::max(mx, v); }
    for (float v : sr.px) CHECK(v >= mn - 1e-5f && v <= mx + 1e-5f);
    // Degrau duro: nada fora de [0,1].
    gfx::Image st(20, 20); for (int y = 0; y < 20; ++y) for (int x = 0; x < 20; ++x) for (int c = 0; c < 3; ++c) st.ref(x, y, c) = x < 10 ? 0.f : 1.f;
    const auto sst = gfx::superResolve(st, 50, 50, 1.0);
    for (float v : sst.px) CHECK(v >= -1e-6f && v <= 1.f + 1e-6f);
}

TEST(gira_frame_gen_interpola_translacao) {
    const auto a = pattern(64, 48, 0.0), b = pattern(64, 48, -4.0);   // b(x) = a(x−4): deslocamento +4 em x
    const auto m = gfx::estimateMotion(a, b, 8, 6);
    int good = 0, tot = 0;
    for (int y = 8; y < 40; ++y) for (int x = 8; x < 56; ++x) { ++tot; if (std::fabs(m.dx[static_cast<std::size_t>(y * 64 + x)] - 4.f) < 0.5f && std::fabs(m.dy[static_cast<std::size_t>(y * 64 + x)]) < 0.5f) ++good; }
    CHECK_MSG(good > tot * 9 / 10, std::to_string(good) + "/" + std::to_string(tot));
    const auto mid = gfx::interpolateFrame(a, b, m, 0.5);
    const auto truth = pattern(64, 48, -2.0);
    double err = 0, errBlend = 0; int n = 0;
    for (int y = 10; y < 38; ++y) for (int x = 10; x < 54; ++x) for (int c = 0; c < 3; ++c) {
        err += std::fabs(mid.at(x, y, c) - truth.at(x, y, c));
        errBlend += std::fabs(0.5f * (a.at(x, y, c) + b.at(x, y, c)) - truth.at(x, y, c)); ++n;
    }
    CHECK_MSG(err / n < 0.02, std::to_string(err / n));
    CHECK(err < errBlend);   // melhor que mistura ingênua
    const auto t0 = gfx::interpolateFrame(a, b, m, 0.0);
    CHECK(gfx::psnr(t0, a) > 60.0);
}
