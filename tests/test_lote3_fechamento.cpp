// Projeto Girassol v3.1.0 — fechamento do Lote 3 (pendências A–D).
//  A) llama.cpp + Filament reais: seleção de .gguf externo por tier, autoload, backend Filament headless.
//  B) Thermal HAL (getThermalHeadroom) com fallback RC por bateria; perfis Snapdragon/Exynos/MediaTek.
//  C) Lema L9 completo: checkpoint TLV da cognição (0x200–0x205), continuação bit a bit.
//  D) Portão MB-v1.0 sequencial (e-processos): parada antecipada com validade anytime (T20-S).
#include "girassol/cognition.hpp"
#include "girassol/engine.hpp"
#include "girassol/graphics.hpp"
#include "girassol/llm_bridge.hpp"
#include "girassol/mbv1.hpp"
#include "girassol/memory_tier_manager.hpp"
#include "girassol/omega.hpp"
#include "girassol/tlv.hpp"
#include "test_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unistd.h>

using namespace girassol;

namespace {

std::filesystem::path freshDir(const char* tag) {
    const auto d = std::filesystem::temp_directory_path() / (std::string("girassol_fech_") + tag + "_" + std::to_string(::getpid()));
    std::error_code ec;
    std::filesystem::remove_all(d, ec);
    std::filesystem::create_directories(d);
    return d;
}

/// Cabeçalho GGUF mínimo válido para probeGguf (magic, versão 3, contagens coerentes) + preenchimento.
void writeFakeGguf(const std::filesystem::path& p, std::size_t bytes, std::uint32_t version = 3) {
    std::vector<unsigned char> b(std::max<std::size_t>(bytes, 64), 0);
    b[0] = 'G'; b[1] = 'G'; b[2] = 'U'; b[3] = 'F';
    for (int k = 0; k < 4; ++k) b[4 + static_cast<std::size_t>(k)] = static_cast<unsigned char>((version >> (8 * k)) & 0xFF);
    b[8] = 1;    // 1 tensor
    b[16] = 1;   // 1 KV
    std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}

void runWorld(World& w, omega::GiraV10OmegaEngine& om, int ticks) {
    for (int t = 0; t < ticks; ++t) { w.step(); om.step(w); }
}

std::vector<std::uint8_t> fullCheckpoint(World& w, omega::GiraV10OmegaEngine& om) {
    auto recs = tlv::worldRecords(w);
    for (auto& r : om.records()) recs.push_back(std::move(r));
    return tlv::encodeFile(recs);
}

} // namespace

// ═════════════ C) Lema L9 completo ═════════════
TEST(fech_c_cognicao_tlv_roundtrip_bit_a_bit_e_tags) {
    World w(tu::smallCfg(4242, 18));
    omega::GiraV10OmegaEngine om(w);
    runWorld(w, om, 24 * 3 + 7);
    const auto& cg = om.cognition();
    CHECK(cg.stats().episodesStored > 0);
    const auto recs = cg.records();
    CHECK(recs.size() == 6);
    for (std::size_t i = 0; i < recs.size(); ++i) CHECK(recs[i].tag == cog::CognitionSystem::kTagFirst + i);
    cog::CognitionSystem other(999);
    std::string err;
    CHECK_MSG(other.applyRecords(recs, &err), err);
    CHECK(other.stateHash() == cg.stateHash());
    const auto again = other.records();
    CHECK(again.size() == recs.size());
    for (std::size_t i = 0; i < recs.size() && i < again.size(); ++i) CHECK(again[i].payload == recs[i].payload);
    // Autômatos de Tsetlin e memória episódica restaurados por completo.
    CHECK(other.tsetlin().clauses() == cg.tsetlin().clauses());
    CHECK(other.memories().size() == cg.memories().size());
    for (const auto& [id, m] : cg.memories()) {
        const auto it = other.memories().find(id);
        CHECK(it != other.memories().end());
        if (it != other.memories().end()) CHECK(it->second.episodes().size() == m.episodes().size());
    }
    // write/read: bloco aninhado com CRC por registro e global.
    tlv::Writer wr; wr.u32(0xABCD1234u); cg.write(wr); wr.u32(0x5A5A5A5Au);
    const auto blob = wr.take();
    {
        tlv::Reader rd(blob.data(), blob.size());
        CHECK(rd.u32() == 0xABCD1234u);
        cog::CognitionSystem third(1);
        CHECK_MSG(third.read(rd, &err), err);
        CHECK(rd.u32() == 0x5A5A5A5Au && rd.atEnd());
        CHECK(third.stateHash() == cg.stateHash());
    }
    // Qualquer bit invertido no bloco é detectado e o estado anterior é preservado (atomicidade).
    Rng rng(77); int accepted = 0;
    cog::CognitionSystem target(5);
    const auto h0 = target.stateHash();
    for (int k = 0; k < 300; ++k) {
        auto g = blob;
        const std::size_t lo = 4 * 8 + 32, hi = (g.size() - 4) * 8;   // dentro do contêiner (após o prefixo de tamanho)
        const std::size_t bit = lo + rng.below(static_cast<std::uint32_t>(hi - lo));
        g[bit / 8] ^= static_cast<std::uint8_t>(1u << (bit % 8));
        tlv::Reader rd(g.data(), g.size());
        (void)rd.u32();
        if (target.read(rd, nullptr)) ++accepted;
    }
    CHECK(accepted == 0);
    CHECK(target.stateHash() == h0);
    // Registros truncados / ausentes / duplicados são recusados sem mutação.
    for (std::size_t i = 0; i < recs.size(); ++i) {
        auto bad = recs; bad[i].payload.resize(bad[i].payload.size() / 2);
        CHECK(!target.applyRecords(bad, nullptr));
        auto missing = recs; missing.erase(missing.begin() + static_cast<std::ptrdiff_t>(i));
        CHECK(!target.applyRecords(missing, nullptr));
    }
    auto dup = recs; dup.push_back(recs[2]);
    CHECK(!target.applyRecords(dup, nullptr));
    CHECK(target.stateHash() == h0);
}

TEST(fech_c_checkpoint_mundo_omega_cognicao_continua_bit_a_bit) {
    const auto cfg = tu::smallCfg(9191, 18);
    World a(cfg);
    omega::GiraV10OmegaEngine oa(a);
    runWorld(a, oa, 24 * 2 + 5);   // meio do dia: listas "do dia" não vazias, cursores > 0
    const auto bytes = fullCheckpoint(a, oa);
    std::string err;
    const auto recs = tlv::decodeFile(bytes, &err);
    CHECK_MSG(recs.has_value(), err);
    World b(cfg);
    omega::GiraV10OmegaEngine ob(b);
    CHECK_MSG(tlv::applyWorldRecords(b, *recs, &err), err);
    CHECK(ob.applyRecords(*recs));
    ob.rebaseAfterRestore(b);
    ob.strata().recomputeDrainage(b);
    {
        auto rb = tlv::worldRecords(b); for (auto& r : ob.records()) rb.push_back(std::move(r));
        CHECK(rb.size() == recs->size());
        for (std::size_t i = 0; i < rb.size() && i < recs->size(); ++i)
            CHECK_MSG(rb[i].tag == (*recs)[i].tag && rb[i].payload == (*recs)[i].payload, "registro divergente: tag " + std::to_string((*recs)[i].tag));
    }
    CHECK(fullCheckpoint(b, ob) == bytes);
    // Continuação atravessando a meia-noite (consolidação noturna, sonhos, fatos, desblindagem).
    runWorld(a, oa, 40);
    runWorld(b, ob, 40);
    CHECK(a.stateHash() == b.stateHash());
    CHECK(oa.cognition().stateHash() == ob.cognition().stateHash());
    CHECK(fullCheckpoint(a, oa) == fullCheckpoint(b, ob));
    CHECK(oa.cognition().stats().thoughts == ob.cognition().stats().thoughts);
}

TEST(fech_c_engine_save_load_continuacao_identica) {
    const auto dir = freshDir("eng");
    DeviceProfile d; d.totalRamBytes = 4ULL << 30; d.availRamBytes = 2ULL << 30; d.bigCores = 4;
    const auto path = (dir / "ck.tlv").string();
    std::string err;
    Engine a(31, d);
    (void)a.step(24 + 11);
    CHECK_MSG(a.saveTlv(path, &err), err);
    const auto b0 = a.tlvBytes();
    (void)a.step(30);
    const auto bA = a.tlvBytes();
    Engine b(31, d);
    (void)b.step(3);                 // estado diferente antes de restaurar
    CHECK_MSG(b.loadTlv(path, &err), err);
    CHECK(b.tlvBytes() == b0);
    (void)b.step(30);
    CHECK(b.tlvBytes() == bA);
    CHECK(b.stateHash() == a.stateHash());
    std::error_code ec; std::filesystem::remove_all(dir, ec);
}

TEST(fech_c_checkpoint_antigo_sem_cognicao_continua_aceito) {
    World w(tu::smallCfg(12, 18));
    omega::GiraV10OmegaEngine om(w);
    runWorld(w, om, 30);
    auto recs = om.records();
    recs.erase(std::remove_if(recs.begin(), recs.end(), [](const tlv::Record& r) { return r.tag >= cog::CognitionSystem::kTagFirst; }), recs.end());
    omega::GiraV10OmegaEngine om2(w);
    CHECK(om2.applyRecords(recs));     // Lote 3 inicial: aceito, cognição mantida
    auto bad = om.records(); bad.back().payload.pop_back();   // cognição presente porém corrompida ⇒ tudo recusado
    omega::GiraV10OmegaEngine om3(w);
    const auto before = tlv::encodeFile(om3.records());
    CHECK(!om3.applyRecords(bad));
    CHECK(tlv::encodeFile(om3.records()) == before);
}

// ═════════════ D) portão sequencial anytime-valid ═════════════
TEST(fech_d_sequencial_descarta_loras_ruins_entre_30_e_60_sondas) {
    mb::PromotionPolicy pol;   // ε = 0.05, δ = 0.01
    Rng rng(2024);
    int within = 0, promoted = 0; long long totalProbes = 0;
    const int runs = 600;
    for (int r = 0; r < runs; ++r) {
        mb::LoraGate gate(pol);
        auto t = gate.beginSequential();
        while (t.status() == mb::SeqStatus::Continuar) (void)t.observe(rng.chance(0.30));
        totalProbes += t.n();
        if (t.status() == mb::SeqStatus::Futil && t.n() >= 30 && t.n() <= 60) ++within;
        if (t.status() == mb::SeqStatus::Aceita) ++promoted;
    }
    CHECK(promoted == 0);
    CHECK_MSG(within >= runs * 95 / 100, "descartes entre 30 e 60 sondas: " + std::to_string(within));
    std::printf("    D: p=0.30 -> media de %.1f sondas ate o descarte (amostra fixa de Hoeffding: n=%d)\n",
                static_cast<double>(totalProbes) / runs, static_cast<int>(std::ceil(std::log(1.0 / mb::deltaForIndex(0.01, 1)) / (2 * 0.05 * 0.05))));
    // p = 0.20 também é descartada até 60 sondas na grande maioria das execuções.
    int ok20 = 0;
    for (int r = 0; r < 400; ++r) {
        mb::LoraGate gate(pol);
        auto t = gate.beginSequential();
        while (t.status() == mb::SeqStatus::Continuar) (void)t.observe(rng.chance(0.20));
        if (t.status() == mb::SeqStatus::Futil && t.n() <= 60) ++ok20;
    }
    CHECK_MSG(ok20 >= 400 * 80 / 100, "p=0.20 descartada ate 60 sondas: " + std::to_string(ok20));
}

TEST(fech_d_sequencial_aceita_lora_boa_muito_antes_da_amostra_fixa) {
    mb::PromotionPolicy pol;
    Rng rng(99);
    TierPlan plan; plan.llmEnabled = true; plan.llmBudgetBytes = 2ULL << 30;
    int accepted = 0; int maxN = 0;
    for (int r = 0; r < 200; ++r) {
        mb::LoraGate gate(pol);
        std::vector<std::uint8_t> probes(1200);
        for (auto& x : probes) x = rng.chance(0.002) ? 1 : 0;
        mb::LoraCandidate c; c.id = "boa"; c.sizeBytes = 1 << 20; c.klMean = 0.05; c.p95LatencyMs = 40; c.energyJPerToken = 0.2;
        const auto d = gate.evaluateSequential(c, probes, plan, 10.0);
        if (d.promoted) ++accepted;
        maxN = std::max(maxN, d.probesUsed);
        CHECK(d.sequential && d.json().find("\"sequential\":true") != std::string::npos);
    }
    const int fixedN = static_cast<int>(std::ceil(std::log(1.0 / mb::deltaForIndex(0.01, 1)) / (2 * 0.05 * 0.05)));
    CHECK(accepted >= 195);
    CHECK_MSG(maxN < fixedN / 3, "sondas maximas " + std::to_string(maxN) + " vs fixo " + std::to_string(fixedN));
    // Fixo com n < 30 continua recusando; sequencial nunca decide antes de 30.
    mb::LoraGate g2(pol);
    auto t = g2.beginSequential();
    for (int i = 0; i < 29; ++i) CHECK(t.observe(false) == mb::SeqStatus::Continuar);
}

TEST(fech_d_teorema_t20s_erro_tipo_i_e_futilidade_controlados) {
    // H0 na fronteira (p = ε): a fração de promoções não pode exceder δ_k (Ville + Basel).
    mb::PromotionPolicy pol; pol.delta = 0.2;   // δ grande para medir a taxa com precisão
    mb::SequentialPolicy sp; sp.maxProbes = 2000;
    Rng rng(31337);
    const int runs = 3000;
    int promotedBoundary = 0, promotedBad = 0, discardedGood = 0;
    for (int r = 0; r < runs; ++r) {
        mb::SequentialProbeTest t(pol.fpMax, mb::deltaForIndex(pol.delta, 1), sp);
        while (t.status() == mb::SeqStatus::Continuar) (void)t.observe(rng.chance(pol.fpMax));
        promotedBoundary += t.status() == mb::SeqStatus::Aceita;
        mb::SequentialProbeTest u(pol.fpMax, mb::deltaForIndex(pol.delta, 1), sp);
        while (u.status() == mb::SeqStatus::Continuar) (void)u.observe(rng.chance(0.08));
        promotedBad += u.status() == mb::SeqStatus::Aceita;
        mb::SequentialProbeTest g(pol.fpMax, mb::deltaForIndex(pol.delta, 1), sp);
        while (g.status() == mb::SeqStatus::Continuar) (void)g.observe(rng.chance(0.01));
        discardedGood += g.status() == mb::SeqStatus::Futil;
    }
    const double d1 = mb::deltaForIndex(pol.delta, 1);
    const double sigma = std::sqrt(d1 * (1 - d1) / runs);
    CHECK_MSG(promotedBoundary <= static_cast<int>((d1 + 3 * sigma) * runs), "p=eps promovidas: " + std::to_string(promotedBoundary));
    CHECK(promotedBad <= static_cast<int>((d1 + 3 * sigma) * runs));
    const double beta = sp.beta, sb = std::sqrt(beta * (1 - beta) / runs);
    CHECK_MSG(discardedGood <= static_cast<int>((beta + 3 * sb) * runs), "boas descartadas: " + std::to_string(discardedGood));
    // Série de Basel: Σ δ_k ≤ δ para qualquer número de avaliações sequenciais.
    double sum = 0; for (int k = 1; k <= 100000; ++k) sum += mb::deltaForIndex(0.01, k);
    CHECK(sum <= 0.01 + 1e-12);
    // O índice k cresce a cada teste sequencial iniciado (promovido ou não).
    mb::LoraGate gate(pol);
    (void)gate.beginSequential(); (void)gate.beginSequential();
    CHECK(gate.evaluations() == 2);
    // E-valores finitos e não negativos em sequências extremas.
    mb::SequentialProbeTest z(0.05, 1e-6, sp);
    for (int i = 0; i < 2000 && z.status() == mb::SeqStatus::Continuar; ++i) (void)z.observe(true);
    CHECK(z.status() == mb::SeqStatus::Futil && std::isfinite(z.eValue()) && z.eValue() >= 0.0);
}

// ═════════════ B) Thermal HAL ═════════════
TEST(fech_b_thermal_hal_e_fallback_rc) {
    TierPlan plan; plan.llmEnabled = true; plan.voiceSampleRate = 32000;
    mb::BiosphereInputs cold; cold.socTempC = 31; cold.batteryTempC = 28; cold.ambientC = 24; cold.powerW = 1.5;
    // NaN ⇒ fallback RC (comportamento idêntico ao do Lote 3).
    {
        mb::BiosphereController a, b;
        mb::BiosphereInputs in = cold;
        const auto da = a.update(in, plan);
        in.thermalHeadroom = std::nan("");
        const auto db = b.update(in, plan);
        CHECK(!db.halUsed && da.fidelity == db.fidelity && da.headroomC == db.headroomC);
        CHECK(db.json().find("\"thermalSource\":\"rc\"") != std::string::npos && db.json().find("\"halHeadroom\":null") != std::string::npos);
    }
    // HAL frio ⇒ fidelidade máxima; HAL perto de SEVERE ⇒ degrada imediatamente mesmo com bateria fria.
    {
        mb::BiosphereController c;
        mb::BiosphereInputs in = cold; in.thermalHeadroom = 0.2; in.vendor = mb::SocVendor::Snapdragon;
        const auto d0 = c.update(in, plan);
        CHECK(d0.halUsed && d0.fidelity == 4);
        CHECK(d0.json().find("\"vendor\":\"Snapdragon\"") != std::string::npos);
        in.thermalHeadroom = 0.92;
        const auto d1 = c.update(in, plan);
        CHECK(d1.fidelity <= 1 && d1.cognitionEveryTicks >= 6 && !d1.llmAllowed);
        in.thermalHeadroom = 1.05;
        const auto d2 = c.update(in, plan);
        CHECK(d2.fidelity == 0 && d2.headroomC < 0.0 && d2.allowedPowerW == 0.0);
        // Recuperação lenta (histerese de 5 amostras) após o HAL esfriar.
        in.thermalHeadroom = 0.1;
        int ups = 0; for (int i = 0; i < 4; ++i) ups += c.update(in, plan).fidelity > 0;
        CHECK(ups == 0);
        CHECK(c.update(in, plan).fidelity == 1);
    }
    // Faixas do HAL.
    CHECK(mb::ThermalScheduler::fidelityByHal(0.49) == 4 && mb::ThermalScheduler::fidelityByHal(0.69) == 3);
    CHECK(mb::ThermalScheduler::fidelityByHal(0.84) == 2 && mb::ThermalScheduler::fidelityByHal(0.99) == 1);
    CHECK(mb::ThermalScheduler::fidelityByHal(1.0) == 0 && mb::ThermalScheduler::fidelityByHal(std::nan("")) == 4);
    mb::ThermalScheduler ts;
    CHECK(!ts.observeHal(-0.1, 10) && !ts.halValid());
    CHECK(!ts.observeHal(std::numeric_limits<double>::infinity(), 10));
    CHECK(ts.observeHal(0.5, 10) && ts.halValid() && std::abs(ts.halHeadroomC(24.0) - 0.5 * (44.0 - 24.0)) < 1e-12);
    // Fabricantes.
    CHECK(mb::socVendorFrom("QTI", "SM8650") == mb::SocVendor::Snapdragon);
    CHECK(mb::socVendorFrom("Qualcomm", "") == mb::SocVendor::Snapdragon);
    CHECK(mb::socVendorFrom("Samsung", "s5e9945") == mb::SocVendor::Exynos);
    CHECK(mb::socVendorFrom("Samsung", "Exynos 2400") == mb::SocVendor::Exynos);
    CHECK(mb::socVendorFrom("Mediatek", "MT6989") == mb::SocVendor::MediaTek);
    CHECK(mb::socVendorFrom("", "Dimensity 9300") == mb::SocVendor::MediaTek);
    CHECK(mb::socVendorFrom("Google", "Tensor G3") == mb::SocVendor::Generico);
    const auto pe = mb::vendorProfile(mb::SocVendor::Exynos), ps = mb::vendorProfile(mb::SocVendor::Snapdragon);
    CHECK(pe.tMaxC < ps.tMaxC && pe.tauS > ps.tauS);
    mb::ThermalScheduler tv; tv.setVendor(mb::SocVendor::MediaTek);
    CHECK(tv.vendor() == mb::SocVendor::MediaTek && tv.tMaxC == mb::vendorProfile(mb::SocVendor::MediaTek).tMaxC);
    tv.rThermal = 12.0; tv.setVendor(mb::SocVendor::MediaTek);   // mesma marca: preserva R adaptado
    CHECK(tv.rThermal == 12.0);
}

// ═════════════ A) modelo externo por tier + backends reais ═════════════
TEST(fech_a_selecao_de_gguf_por_tier_sem_teto_de_4gb) {
    using LM = MemoryTierManager::LocalModel;
    const std::uint64_t G = MemoryTierManager::kGiB, M = MemoryTierManager::kMiB;
    std::vector<LM> models = {{"/m/a.gguf", "qwen2.5-0.5b-instruct-q4_k_m.gguf", 400 * M, true},
                              {"/m/b.gguf", "qwen2.5-1.5b-instruct-q4_k_m.gguf", 1100 * M, true},
                              {"/m/c.gguf", "qwen2.5-3b-instruct-q4_k_m.gguf", 2 * G, true},
                              {"/m/d.gguf", "qwen2.5-7b-instruct-q4_k_m.gguf", 4700 * M, true},
                              {"/m/e.gguf", "qwen2.5-14b-instruct-q4_k_m.gguf", 9 * G, true},
                              {"/m/x.gguf", "corrompido.gguf", 100 * M, false}};
    int prevIdx = -1; std::uint64_t prevBytes = 0;
    for (std::uint64_t ram : {2ULL, 4ULL, 8ULL, 12ULL, 24ULL, 32ULL}) {
        DeviceProfile d; d.totalRamBytes = ram * G; d.availRamBytes = ram * G / 2; d.bigCores = 4;
        const auto p = MemoryTierManager::plan(d);
        const int ti = MemoryTierManager::tierIndex(p.tier);
        CHECK(ti >= prevIdx && ti >= 0 && ti <= 3);
        prevIdx = ti;
        const int sel = MemoryTierManager::selectLocalModel(p, models);
        if (sel >= 0) {
            const auto& m = models[static_cast<std::size_t>(sel)];
            CHECK(m.valid && m.bytes + p.llmKvBytes <= p.llmBudgetBytes);
            CHECK(m.bytes >= prevBytes);     // monotônico: mais RAM nunca escolhe modelo menor
            prevBytes = m.bytes;
            std::printf("    A: %2llu GB tier=%s(%d) -> %s\n", static_cast<unsigned long long>(ram), MemoryTierManager::tierName(p.tier), ti, m.name.c_str());
        }
    }
    CHECK(prevBytes > 4 * G);   // 32 GB carrega modelo > 4 GB (sem teto fixo)
    {   // Tier 0 (2 GB): modo micro — um .gguf pequeno no disco é usado; simbólico só sem .gguf utilizável
        DeviceProfile d2; d2.totalRamBytes = 2 * G; d2.availRamBytes = G; d2.bigCores = 4;
        const auto p2 = MemoryTierManager::plan(d2);
        CHECK(MemoryTierManager::tierIndex(p2.tier) == 0);
        CHECK(p2.llmEnabled && p2.llmModel.empty() && p2.llmContext == 512);
        CHECK(p2.llmKvBytes == MemoryTierManager::kMicroReserveBytes);
        std::vector<LM> micro = {{"/m/s.gguf", "stories260K.gguf", 1185376, true},
                                 {"/m/m.gguf", "smollm2-135m-q4.gguf", 100 * M, true}, models[0], models[1]};
        const int s2 = MemoryTierManager::selectLocalModel(p2, micro);
        CHECK(s2 == 1);   // o maior que cabe: 135M (o 0.5B de 400 MiB + reserva não cabe com 1 GiB livre)
        std::printf("    A:  2 GB tier=2GB(0) -> %s (modo micro)\n", s2 >= 0 ? micro[static_cast<std::size_t>(s2)].name.c_str() : "simbolico");
        CHECK(MemoryTierManager::selectLocalModel(p2, {}) == -1);
    }
    TierPlan off; off.llmEnabled = false; off.llmBudgetBytes = 8 * G;
    CHECK(MemoryTierManager::selectLocalModel(off, models) == -1);
    TierPlan tiny; tiny.llmEnabled = true; tiny.llmBudgetBytes = 300 * M;
    CHECK(MemoryTierManager::selectLocalModel(tiny, models) == -1);   // nada cabe ⇒ simbólico
    TierPlan huge; huge.llmEnabled = true; huge.llmBudgetBytes = ~0ULL; huge.llmKvBytes = ~0ULL;
    CHECK(MemoryTierManager::selectLocalModel(huge, models) == -1);   // sem overflow em bytes + KV
}

TEST(fech_a_autoload_modelo_externo_e_fallback_simbolico) {
    const auto dir = freshDir("models");
    DeviceProfile d; d.totalRamBytes = 8ULL << 30; d.availRamBytes = 4ULL << 30; d.bigCores = 4;
    Engine e(5, d);
    // Diretório vazio ⇒ fallback simbólico explícito.
    auto j = e.autoloadModel(dir.string(), 2);
    CHECK(j.find("\"mode\":\"simbolico\"") != std::string::npos && j.find("\"selected\":\"\"") != std::string::npos);
    CHECK(e.autoloadModel((dir / "inexistente").string(), 2).find("\"loaded\":false") != std::string::npos);
    // Arquivos: um inválido, dois válidos; o maior que cabe é escolhido.
    writeFakeGguf(dir / "pequeno.gguf", 4096);
    writeFakeGguf(dir / "maior.GGUF", 8192);
    writeFakeGguf(dir / "versao9.gguf", 9000, 9);
    { std::ofstream(dir / "leia-me.txt") << "nao e modelo"; }
    j = e.autoloadModel(dir.string(), 2);
    CHECK_MSG(j.find("\"selected\":\"maior.GGUF\"") != std::string::npos, j);
    CHECK(j.find("\"name\":\"versao9.gguf\",\"bytes\":9000,\"valid\":false") != std::string::npos);
    CHECK(j.find("leia-me") == std::string::npos);
    CHECK(j.find(llamaCompiled() ? "\"llamaCompiled\":true" : "\"llamaCompiled\":false") != std::string::npos);
    // GGUF falso não carrega (llama.cpp recusa) ⇒ continua simbólico, sem travar.
    CHECK(j.find("\"loaded\":false") != std::string::npos);
    // Inferência real (CI nativo-real baixa um GGUF minúsculo e define GIRASSOL_TEST_GGUF).
    if (const char* real = std::getenv("GIRASSOL_TEST_GGUF"); real && *real && llamaCompiled()) {
        const auto rd = freshDir("real");
        std::error_code ec;
        std::filesystem::copy_file(real, rd / "real.gguf", ec);
        CHECK_MSG(!ec, ec.message());
        const auto jr = e.autoloadModel(rd.string(), 2);
        CHECK_MSG(jr.find("\"loaded\":true") != std::string::npos && jr.find("\"mode\":\"llm\"") != std::string::npos, jr);
        std::string err;
        auto be = createLlamaBackend((rd / "real.gguf").string(), 256, 2, &err);
        CHECK_MSG(be != nullptr, err);
        if (be) {
            const auto out = be->generate("Era uma vez", 12, 7);
            CHECK(out.has_value());
            const auto out2 = be->generate("Era uma vez", 12, 7);
            CHECK(out2.has_value() && out == out2);   // determinístico com a mesma semente
            std::printf("    A: inferencia llama.cpp real: \"%s\"\n", out ? out->substr(0, 60).c_str() : "");
        }
        std::filesystem::remove_all(rd, ec);
    }
    std::error_code ec; std::filesystem::remove_all(dir, ec);
}

TEST(fech_a_backend_grafico_real_ou_nulo_headless) {
    auto be = gfx::createRenderBackend();
    CHECK(be != nullptr);
#if defined(GIRASSOL_WITH_FILAMENT)
    CHECK(gfx::filamentAvailable());
    CHECK(std::string(be->name()).rfind("filament", 0) == 0);
#else
    CHECK(!gfx::filamentAvailable());
#endif
    CHECK(be->attach(nullptr, 96, 64));
    be->setMaterialDir("/nao/existe");
    be->resize(128, 72);
    gfx::FrameData fd; fd.side = 8;
    fd.heights.assign(64, 1.f); fd.biomass.assign(64, 18.f); fd.water.assign(64, 800.f); fd.fire.assign(64, 0.f); fd.faunaDensity.assign(64, 0.9f); fd.faunaKind.assign(64, 0U); fd.structureKind.assign(64, 1U); fd.structureKind[0] = 2U;  // água, árvores, mamíferos, ocas e casas no backend Filament
    for (int i = 0; i < 5; ++i) CHECK(be->render(fd));
    gfx::FrameData bad = fd; bad.heights.resize(10);
    CHECK(!be->render(bad));           // dados inconsistentes recusados
    gfx::FrameData badFauna = fd; badFauna.faunaKind.resize(1);
    CHECK(!be->render(badFauna));
    gfx::FrameData badStructure = fd; badStructure.structureKind.resize(2);
    CHECK(!be->render(badStructure));
    CHECK(be->framesRendered() == 5);
    be->detach();
    be->detach();                      // detach idempotente
}
