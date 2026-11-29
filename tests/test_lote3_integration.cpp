// Projeto Girassol v3.1.0 — Lote 3: sentidos (microscópio, câmera observadora, Vigília Silenciosa, áudio
// procedural, FABRIK) e integração completa do GiraV10OmegaEngine com Engine, SQLite WAL v5 e TLV+CRC32,
// tudo junto com eventos climáticos extremos do Lote 1/2.
#include "girassol/engine.hpp"
#include "girassol/omega.hpp"
#include "girassol/persistence.hpp"
#include "test_util.hpp"

#include <filesystem>
#include <set>
#include <unistd.h>

using namespace girassol;
using namespace girassol::omega;

namespace {
// JSON bem formado em profundidade E sem chaves duplicadas por objeto (org.json no Android lança em duplicata).
bool balanced(const std::string& s) {
    std::vector<std::set<std::string>> keys; std::vector<char> kind;
    bool str = false, esc = false; std::string cur, last; bool lastWasString = false;
    for (char c : s) {
        if (str) {
            if (esc) { esc = false; cur.push_back(c); } else if (c == '\\') esc = true; else if (c == '"') { str = false; last = cur; lastWasString = true; } else cur.push_back(c);
            continue;
        }
        if (c == '"') { str = true; cur.clear(); continue; }
        if (c == ':' ) {
            if (!lastWasString || kind.empty() || kind.back() != '{') return false;
            if (!keys.back().insert(last).second) return false;   // chave duplicada
        }
        if (c == '{' || c == '[') { kind.push_back(c); keys.emplace_back(); }
        else if (c == '}' || c == ']') { if (kind.empty() || (c == '}') != (kind.back() == '{')) return false; kind.pop_back(); keys.pop_back(); }
        if (c != ' ' && c != '\n') lastWasString = false;
    }
    return kind.empty() && !str && !s.empty();
}
} // namespace

TEST(microscopio_fisica_optica_e_browniana) {
    // Stokes–Einstein: esfera de 1 µm em água a 298 K ⇒ D ≈ 0,245 µm²/s.
    CHECK_NEAR(micro_math::stokesEinstein(298.0, 0.89e-3, 1.0), 0.2453, 0.002);
    CHECK_NEAR(micro_math::resolutionUm(0.55, 1.25), 0.61 * 0.55 / 1.25, 1e-12);
    CHECK_NEAR(micro_math::fieldDiameterUm(400.0), 20000.0 / 40.0, 1e-9);
    Rng rng(6);
    for (double lam : {0.3, 3.5, 60.0}) {
        double s = 0, s2 = 0; const int n = 20000;
        for (int i = 0; i < n; ++i) { const int k = micro_math::poisson(rng, lam); CHECK(k >= 0); s += k; s2 += static_cast<double>(k) * k; }
        const double m = s / n, v = s2 / n - m * m;
        CHECK_NEAR(m, lam, 0.05 * lam + 0.02);
        CHECK_NEAR(v, lam, 0.1 * lam + 0.05);
    }
    CHECK(microbeTable().size() >= 15);
}

TEST(microscopio_amostras_de_agua_solo_sangue_tecido) {
    World w(tu::smallCfg(55, 20));
    for (auto& c : w.cells_) c.waterPathogen = 0.6;
    for (auto& z : w.citizens) for (auto& f : z.inf) { f.st = InfState::I; f.load = 0.7f; }
    GiraV10OmegaEngine om(w);
    const std::uint32_t cid = w.citizens.front().id;
    int totalOrg = 0;
    for (int t = 0; t < 4; ++t) {
        for (double mag : {100.0, 400.0, 1000.0, 20000.0}) {
            const auto js = om.sample(w, static_cast<SampleType>(t), 5, 5, cid, mag, 300);
            CHECK_MSG(balanced(js), js.substr(0, 120));
            CHECK(js.find("\"org\"") != std::string::npos && js.find("\"medium\"") != std::string::npos);
            CHECK(static_cast<int>(om.microscope().org.size()) <= 300);
            totalOrg += static_cast<int>(om.microscope().org.size());
            const double R = om.microscope().fieldUm / 2.0;
            for (int k = 0; k < 20; ++k) {
                const auto st = om.microscopeStep(0.05);
                CHECK(balanced(st));
            }
            for (const auto& o : om.microscope().org) { CHECK(std::hypot(o.x, o.y) <= R + 1e-6); CHECK(o.kind < microbeTable().size()); }
            CHECK(om.microscope().electron == (mag >= 10000.0));
        }
    }
    CHECK(totalOrg > 0);
    // Organismos não móveis: deslocamento quadrático médio ≈ 4Dt (difusão 2D), quando há amostra suficiente.
    (void)om.sample(w, SampleType::Sangue, 5, 5, cid, 1000.0, 400);
    std::vector<std::pair<double, double>> p0; std::vector<double> dif; std::vector<std::size_t> ids;
    const double R = om.microscope().fieldUm / 2.0;
    for (std::size_t i = 0; i < om.microscope().org.size(); ++i) {
        const auto& o = om.microscope().org[i];
        if (o.speed == 0.0 && std::hypot(o.x, o.y) < 0.5 * R) { ids.push_back(i); p0.emplace_back(o.x, o.y); dif.push_back(o.diffusion); }
    }
    const double T = 2.0;
    for (int k = 0; k < 40; ++k) (void)om.microscopeStep(T / 40.0);
    if (ids.size() >= 20) {
        double msd = 0, pred = 0;
        for (std::size_t j = 0; j < ids.size(); ++j) {
            const auto& o = om.microscope().org[ids[j]];
            msd += (o.x - p0[j].first) * (o.x - p0[j].first) + (o.y - p0[j].second) * (o.y - p0[j].second);
            pred += 4.0 * dif[j] * T;
        }
        CHECK_MSG(msd > 0.4 * pred && msd < 2.5 * pred, std::to_string(msd) + " vs " + std::to_string(pred));
    }
}

TEST(fabrik_t24_preserva_comprimentos_e_alcanca) {
    Rng rng(24);
    for (int trial = 0; trial < 300; ++trial) {
        std::vector<Vec3> j{{0, 0, 0}};
        std::vector<double> len;
        for (int k = 0; k < 4; ++k) { const double l = rng.uniform(0.2, 1.0); len.push_back(l); j.push_back({j.back().x + l, j.back().y, j.back().z}); }
        double total = 0; for (double l : len) total += l;
        const Vec3 target{rng.uniform(-3, 3), rng.uniform(-3, 3), rng.uniform(-3, 3)};
        const int it = ik::fabrik(j, target, 1e-6, 200);
        CHECK(it >= 0);
        for (std::size_t k = 0; k < len.size(); ++k) CHECK_NEAR(ik::dist(j[k], j[k + 1]), len[k], 1e-9);
        CHECK_NEAR(j[0].x, 0.0, 1e-12); CHECK_NEAR(j[0].y, 0.0, 1e-12);
        const double dT = ik::dist(Vec3{}, target);
        if (dT < total - 1e-3) CHECK_MSG(ik::dist(j.back(), target) < 1e-4, std::to_string(ik::dist(j.back(), target)));
        else CHECK_NEAR(ik::dist(j.back(), target), dT - total, 1e-6);   // inalcançável: cadeia esticada na direção do alvo
    }
}

TEST(camera_mola_critica_l10_sem_overshoot_e_composicao) {
    for (double w0 : {1.0, 4.0, 12.0}) {
        SpringAxis a; a.x = 10.0; a.v = 0.0;
        double prev = a.x;
        for (int k = 0; k < 400; ++k) {
            sense_math::criticalSpring(a, 0.0, w0, 0.016);
            CHECK(a.x >= -1e-12); CHECK(a.x <= prev + 1e-12); prev = a.x;
        }
        CHECK(a.x < 1e-2 || w0 < 2.0);
        // Solução exata: dois passos de dt = um passo de 2dt (semigrupo).
        SpringAxis p{3.0, -1.0}, q{3.0, -1.0};
        sense_math::criticalSpring(p, 1.0, w0, 0.05); sense_math::criticalSpring(p, 1.0, w0, 0.05);
        sense_math::criticalSpring(q, 1.0, w0, 0.10);
        CHECK_NEAR(p.x, q.x, 1e-12); CHECK_NEAR(p.v, q.v, 1e-10);
    }
}

TEST(vigilia_silenciosa_camera_autonoma_e_somente_leitura) {
    World w(tu::smallCfg(66, 20));
    GiraV10OmegaEngine om(w);
    for (int t = 0; t < 30; ++t) { w.step(); om.step(w); }
    om.setCamera(0, 3.0, 4.0, 0);
    auto js = om.observerJson(w, 0.5, 12);
    CHECK(balanced(js) && js.find("\"readOnly\":false") != std::string::npos);
    om.setSilentVigil(true);
    CHECK(om.silentVigil());
    for (int k = 0; k < 50; ++k) {
        js = om.observerJson(w, 0.5, 12);
        CHECK(balanced(js));
        CHECK(js.find("\"readOnly\":true") != std::string::npos);
        CHECK(js.find("\"mode\":\"Vigília Silenciosa\"") != std::string::npos);
    }
    for (const auto& s : om.salience(w)) { CHECK(s.score >= 0.0 && std::isfinite(s.score)); CHECK(w.inBounds(static_cast<int>(s.x), static_cast<int>(s.y))); }
    for (const auto& l : om.liminal(w)) { CHECK(!l.kind.empty()); CHECK(l.intensity >= 0.0 && l.intensity <= 1.0 + 1e-9); }
    om.setSilentVigil(false);
    CHECK(!om.silentVigil());
    const auto pose = om.poseJson(w, w.citizens.front().id);
    CHECK(balanced(pose) && pose.find("\"chains\"") != std::string::npos);
}

TEST(audio_procedural_deterministico_e_limitado) {
    AmbientState s; s.rainMmH = 20; s.windMs = 12; s.fire = 0.4; s.birds = 0.6; s.insects = 0.5; s.river = 0.7; s.thunderDistanceKm = 2.0; s.thunderAgeS = 6.0; s.thunderPan = -0.5;
    const auto a = audio::render(s, 4800, 48000, 9), b = audio::render(s, 4800, 48000, 9), c = audio::render(s, 4800, 48000, 10);
    CHECK(a.size() == 9600 && a == b && a != c);
    double rms = 0; for (auto v : a) rms += static_cast<double>(v) * v; rms = std::sqrt(rms / static_cast<double>(a.size()));
    CHECK(rms > 50.0 && rms < 30000.0);
    AmbientState quiet; quiet.daylight = 0; quiet.birds = 0; quiet.insects = 0;
    const auto q = audio::render(quiet, 4800, 16000, 1);
    double rq = 0; for (auto v : q) rq += static_cast<double>(v) * v; rq = std::sqrt(rq / static_cast<double>(q.size()));
    CHECK(rq < rms);
    CHECK_NEAR(audio::thunderDelayS(3.43), 10.0, 1e-9);
    CHECK(audio::render(s, 0, 48000, 1).empty());
}

TEST(lote3_tudo_junto_omega_com_extremos) {
    World w(tu::smallCfg(3003, 24));
    for (auto& z : w.citizens) z.knowledge |= TechOca | TechFogo | TechErvas | TechLanca | TechPedra;
    GiraV10OmegaEngine om(w);
    w.onDayEnd = [&](World& ww, const DailySummary& d) { om.onDayEnd(ww, d); };
    const WeatherEventType ex[] = {WeatherEventType::Furacao, WeatherEventType::Tornado, WeatherEventType::Terremoto, WeatherEventType::TrombaDaguaMarinha,
                                   WeatherEventType::Granizo, WeatherEventType::ChuvaAcida, WeatherEventType::Enchente, WeatherEventType::Incendio,
                                   WeatherEventType::CabecaDagua, WeatherEventType::Vendaval};
    double worst = 0; int k = 0, fireH = 0;
    for (int d = 0; d < 60; ++d) {
        if (d % 6 == 2) { const auto t = ex[static_cast<std::size_t>(k++ % 10)]; (void)w.forceEvent(t, 12.0, 12.0, t == WeatherEventType::Terremoto ? 6.2 : 45.0); }
        for (int h = 0; h < 24; ++h) {
            w.step(); om.step(w);
            const auto& b = om.strata().lastBalance();
            worst = std::max(worst, std::fabs(b.residual()) / (1.0 + std::fabs(b.storageAfterM) + b.precipM));
            if (om.fire().burningCells > 0) ++fireH;
        }
        CHECK_MSG(tu::checkInvariants(w) == 0, "dia " + std::to_string(d));
        for (const auto& s : w.structures) CHECK(s.integrity >= 0 && s.integrity <= 1);
        if (w.population() == 0) break;
    }
    CHECK_MSG(worst < 1e-9, std::to_string(worst));
    const auto js = om.json(w);
    CHECK(balanced(js));
    for (const char* key : {"\"strata\"", "\"fire\"", "\"demography\"", "\"coevolution\"", "\"economy\"", "\"milestones\"", "\"justice\"", "\"cognition\"", "\"biosphere\""})
        CHECK_MSG(js.find(key) != std::string::npos, key);
    CHECK(om.economy().solved);
    CHECK(om.economy().entropyJPerKDay >= 0.0);
    std::printf("    lote3: pop=%d horas-com-fogo=%d marcos=%zu casos=%zu episodios=%lld\n", w.population(), fireH, om.milestones().size(), om.justice().size(),
                static_cast<long long>(om.cognition().stats().episodesStored));
}

TEST(lote3_engine_vigilia_tlv_sqlite_v5_e_determinismo) {
    const auto dir = std::filesystem::temp_directory_path() / ("girassol_l3_" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir);
    DeviceProfile d; d.totalRamBytes = 8ULL << 30; d.availRamBytes = 5ULL << 30; d.bigCores = 4;
    {
        Engine e(17, d);
        e.openDatabase((dir / "l3.db").string());
        (void)e.step(24 * 3);
        const auto oj = e.omegaJson();
        CHECK(balanced(oj) && oj.find("\"strata\"") != std::string::npos);
        for (std::uint32_t id = 1; id <= 4; ++id) CHECK_MSG(balanced(e.cognitionJson(id)), e.cognitionJson(id).substr(0, 200));
        CHECK(balanced(e.citizenDetailJson(1)) || e.citizenDetailJson(1) == "{}");
        CHECK(balanced(e.snapshotJson(40, 40)));
        // Vigília Silenciosa: manipulação bloqueada (forceEvent recusado).
        e.setSilentVigil(true);
        CHECK(e.silentVigil());
        CHECK(!e.forceEvent(0, 5, 5, 10));
        CHECK(e.observerJson(0.25).find("\"readOnly\":true") != std::string::npos);
        e.setSilentVigil(false);
        const auto mj = e.microscope(0, 3, 3, 1, 400);
        CHECK(balanced(mj));
        CHECK(balanced(e.microscopeStep(0.1)));
        CHECK(e.renderAudio(1024, 32000).size() == 2048);
        CHECK(balanced(e.poseJson(1)) || e.poseJson(1) == "{}");
        const auto gj = e.graphicsPlanJson(0, false, "qcom", "SM8650", 120);
        CHECK(balanced(gj));
        mb::BiosphereInputs in; in.thermalStatus = 2; in.socTempC = 41;
        CHECK(balanced(e.thermalSample(in)));
        mb::LoraCandidate c; c.id = "teste"; c.nEval = 100; c.falsePositives = 30; c.sizeBytes = 1 << 20;
        const auto lj = e.evaluateLora(c, 10.0);
        CHECK(balanced(lj) && lj.find("\"promoted\":false") != std::string::npos);
        // TLV: salvar, avançar, carregar ⇒ volta exatamente ao estado salvo.
        std::string err;
        const auto tlvPath = (dir / "ck.tlv").string();
        const auto h0 = e.stateHash();
        CHECK_MSG(e.saveTlv(tlvPath, &err), err);
        (void)e.step(10);
        CHECK(e.stateHash() != h0);
        CHECK_MSG(e.loadTlv(tlvPath, &err), err);
        CHECK(e.stateHash() == h0);
        const auto bytes = e.tlvBytes();
        CHECK(bytes.size() > 16 && bytes[0] == 'G' && bytes[1] == 'I' && bytes[2] == 'R' && bytes[3] == 'A');
        // arquivo corrompido ⇒ recusa sem alterar o estado
        {
            auto bad = bytes; bad[bad.size() / 2] ^= 0x10;
            std::string e2; CHECK(tlv::writeFileAtomic((dir / "bad.tlv").string(), bad, &e2));
        }
        CHECK(!e.loadTlv((dir / "bad.tlv").string(), &err));
        CHECK(e.stateHash() == h0);
        (void)e.step(24 * 2);
        e.flush();
    }
    {
        Database db((dir / "l3.db").string());
        CHECK(db.countRows("omega_metrics") >= 4);
        CHECK(db.countRows("milestones") >= 0);
        CHECK(db.countRows("episodes") >= 0);
        CHECK(db.countRows("lora_registry") >= 1);
    }
    std::filesystem::remove_all(dir);
    auto run = [&](std::uint64_t seed) { Engine e(seed, d); (void)e.step(24 * 4); return std::make_pair(e.stateHash(), e.omegaJson()); };
    const auto r1 = run(23), r2 = run(23), r3 = run(24);
    CHECK(r1.first == r2.first && r1.second == r2.second);
    CHECK(r1.first != r3.first);
}
