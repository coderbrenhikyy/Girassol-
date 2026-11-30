// Projeto Girassol v3.1.0 — engine.cpp
#include "girassol/detmath.hpp"
#include "girassol/engine.hpp"
#include "girassol/GirassolAstronomy.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <tuple>
#include <sstream>

namespace girassol {
namespace { double satVaporHpaRatio(double t, double td) { return meso::satVaporHpa(td) / meso::satVaporHpa(t); } }

Engine::Engine(std::uint64_t seed, const DeviceProfile& device) : device_(device), plan_(MemoryTierManager::plan(device)) {
    WorldConfig cfg;
    cfg.seed = seed;
    cfg.gridSide = plan_.gridSide;
    cfg.maxCitizens = plan_.maxCitizens;
    cfg.foundingCitizens = 0;   // Biosfera abre sem população ou estruturas; a fundação deve ser explícita.
    cfg.historyCapacity = std::max<std::uint64_t>(256, plan_.historyCapacity);
    world_ = std::make_unique<World>(cfg);
    omega_ = std::make_unique<omega::GiraV10OmegaEngine>(*world_);
    gfxPlan_ = gfx::planGraphics(device.totalRamBytes, gfx::SocInfo{}, 0, false, 60);
    installDayHook();
}

void Engine::installDayHook() {
    // Um único gancho de fim de dia: primeiro o Omega (que lê os buffers diários), depois o SQLite.
    world_->onDayEnd = [this](World& w, const DailySummary& d) {
        omega_->onDayEnd(w, d);
        auto out = omega_->takeDayOut();
        if (!db_) return;
        try {
            db_->saveDay(w, d);
            OmegaDayRecord r;
            r.day = d.day;
            for (const auto& [id, mem] : omega_->cognition().memories())
                for (const auto& e : mem.episodes())
                    if (e.tick > w.tick() - 24 && e.kind != cog::EpisodeKind::Sonho)
                        r.episodes.push_back({id, e.tick, cog::episodeKindName(e.kind), e.valence, e.importance, e.text});
            std::sort(r.episodes.begin(), r.episodes.end(), [](const auto& a, const auto& b) { return std::tie(a.citizen, a.tick) < std::tie(b.citizen, b.tick); });
            for (auto& [c, t] : out.facts) r.facts.push_back({c, std::move(t)});
            for (auto& [c, t] : out.dreams) r.dreams.push_back({c, std::move(t)});
            static const char* stg[] = {"Escuta", "Reconhecimento", "Reparacao", "Reintegracao", "Encerrado"};
            for (const auto& j : out.justiceChanged)
                r.justice.push_back({j.id, j.offender, j.victim, stg[static_cast<int>(j.stage)], j.opened, j.closed, j.reparationKcal, j.recidivism});
            for (const auto& m : out.milestonesReached) r.milestones.push_back({m.id, m.name, m.tick});
            r.metricsJson = std::move(out.metricsJson);
            db_->saveOmegaDay(r);
        } catch (const std::exception& e) {
            w.log(LogKind::Rollover, 0, std::string("Falha ao gravar dia (mantido em RAM): ") + e.what());
        }
    };
}

void Engine::stepLocked(int ticks) {
    for (int i = 0; i < ticks; ++i) {
        world_->step();
        omega_->step(*world_);
        // Gravação incremental a cada 6 h simuladas (o fechamento diário completo continua no onDayEnd).
        if (db_ && world_->tick() % 6 == 0) {
            try { lastIncremental_ = db_->saveIncremental(*world_); }
            catch (const std::exception& e) { world_->log(LogKind::Rollover, 0, std::string("Falha na gravação incremental: ") + e.what()); }
        }
    }
}

int Engine::step(int ticks) {
    std::lock_guard lk(mu_);
    stepLocked(std::clamp(ticks, 0, 24 * 365));
    return world_->population();
}

int Engine::catchUp(double elapsedRealSec, int maxTicks) {
    std::lock_guard lk(mu_);
    if (!std::isfinite(elapsedRealSec) || elapsedRealSec <= 0.0) return 0;
    maxTicks = std::clamp(maxTicks, 0, 24 * 365);
    carry_ += std::min(elapsedRealSec, 3.0e7) * timeScale_ / 3600.0;
    const int n = static_cast<int>(std::min<double>(std::floor(carry_), maxTicks));
    carry_ -= n;
    if (carry_ > maxTicks) carry_ = 0.0;   // atraso excessivo: descarta (o mundo não "corre" infinitamente para alcançar)
    stepLocked(n);
    if (meso_ && n > 0) meso_->step(static_cast<double>(n));   // a meteorologia continental anda com o relógio do mundo
    return n;
}

void Engine::setTimeScale(double s) {
    std::lock_guard lk(mu_);
    timeScale_ = std::isfinite(s) ? std::clamp(s, 1.0, 3600.0) : 60.0;
}
double Engine::timeScale() { std::lock_guard lk(mu_); return timeScale_; }
int Engine::lastIncrementalRows() { std::lock_guard lk(mu_); return lastIncremental_; }

void Engine::flush() {
    std::lock_guard lk(mu_);
    if (!db_) return;
    try {
        lastIncremental_ = db_->saveIncremental(*world_);
        db_->saveSnapshot(*world_);
        db_->checkpoint();
        if (!tlvPath_.empty()) {
            std::vector<tlv::Record> recs = tlv::worldRecords(*world_);
            for (auto& r : omega_->records()) recs.push_back(std::move(r));
            std::string err;
            if (!tlv::writeFileAtomic(tlvPath_, tlv::encodeFile(recs), &err)) world_->log(LogKind::Rollover, 0, "Falha no checkpoint TLV: " + err);
        }
    } catch (const std::exception& e) {
        world_->log(LogKind::Rollover, 0, std::string("Falha no flush: ") + e.what());
    }
}

std::string Engine::citizenDetailJson(std::uint32_t id) { std::lock_guard lk(mu_); return world_->citizenDetailJson(id); }

std::string Engine::snapshotJson(int maxCitizens, int maxLines) {
    std::lock_guard lk(mu_);
    return world_->snapshotJson(std::clamp(maxCitizens, 0, 4096), std::clamp(maxLines, 0, 512));
}

std::vector<float> Engine::mapLayers() { std::lock_guard lk(mu_); return world_->mapLayers(); }
int Engine::side() { std::lock_guard lk(mu_); return world_->side(); }
std::uint64_t Engine::stateHash() { std::lock_guard lk(mu_); return world_->stateHash(); }

void Engine::openDatabase(const std::string& path) {
    std::lock_guard lk(mu_);
    db_ = std::make_unique<Database>(path, plan_.sqliteCacheKiB);
    tlvPath_ = path + ".tlv";
    installDayHook();
}

bool Engine::setLlmModel(const std::string& ggufPath, int nCtx, int nThreads, std::string* err) {
    std::lock_guard lk(mu_);
    if (!plan_.llmEnabled) { if (err) *err = "tier sem orcamento para LLM; usando fallback deterministico"; world_->setLlm(nullptr); return false; }
    auto be = createLlamaBackend(ggufPath, nCtx > 0 ? std::min(nCtx, plan_.llmContext) : plan_.llmContext, std::clamp(nThreads, 1, 8), err);
    world_->setLlm(be);
    return be != nullptr;
}

std::string Engine::autoloadModel(const std::string& modelsDir, int nThreads) {
    std::lock_guard lk(mu_);
    namespace fs = std::filesystem;
    std::vector<MemoryTierManager::LocalModel> models;
    std::error_code ec;
    if (!modelsDir.empty() && fs::is_directory(modelsDir, ec)) {
        for (fs::directory_iterator it(modelsDir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            std::string ext = it->path().extension().string();
            for (auto& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (ext != ".gguf") continue;
            MemoryTierManager::LocalModel m;
            m.path = it->path().string(); m.name = it->path().filename().string();
            const auto info = probeGguf(m.path);
            m.valid = info.ok; m.bytes = info.fileBytes;
            models.push_back(std::move(m));
            if (models.size() >= 64) break;
        }
    }
    std::sort(models.begin(), models.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    const int sel = MemoryTierManager::selectLocalModel(plan_, models);
    bool loaded = false; std::string err;
    if (sel >= 0) {
        const auto& m = models[static_cast<std::size_t>(sel)];
        auto be = createLlamaBackend(m.path, plan_.llmContext, std::clamp(nThreads, 1, 8), &err);
        loaded = be != nullptr;
        world_->setLlm(be);
    } else {
        world_->setLlm(nullptr);
        err = models.empty() ? "nenhum .gguf no armazenamento interno" : "nenhum .gguf valido cabe no orcamento do tier";
    }
    auto esc = [](const std::string& x) {
        std::string o; for (char ch : x) { if (ch == '"' || ch == '\\') o += '\\'; if (static_cast<unsigned char>(ch) >= 0x20) o += ch; } return o;
    };
    std::ostringstream j;
    j << "{\"llamaCompiled\":" << (llamaCompiled() ? "true" : "false") << ",\"tier\":\"" << MemoryTierManager::tierName(plan_.tier)
      << "\",\"tierIndex\":" << MemoryTierManager::tierIndex(plan_.tier) << ",\"llmBudgetBytes\":" << plan_.llmBudgetBytes
      << ",\"kvBytes\":" << plan_.llmKvBytes << ",\"context\":" << plan_.llmContext << ",\"candidates\":[";
    for (std::size_t i = 0; i < models.size(); ++i)
        j << (i ? "," : "") << "{\"name\":\"" << esc(models[i].name) << "\",\"bytes\":" << models[i].bytes << ",\"valid\":" << (models[i].valid ? "true" : "false") << "}";
    j << "],\"selected\":\"" << (sel >= 0 ? esc(models[static_cast<std::size_t>(sel)].name) : std::string()) << "\",\"loaded\":" << (loaded ? "true" : "false")
      << ",\"mode\":\"" << (loaded ? "llm" : "simbolico") << "\",\"error\":\"" << esc(err) << "\"}";
    return j.str();
}

std::vector<std::int16_t> Engine::synthesize(std::uint32_t citizenId, const std::string& text, int sampleRate) {
    std::lock_guard lk(mu_);
    for (const auto& z : world_->citizens)
        if (z.id == citizenId) {
            if (z.mute || !z.alive) return {};
            // Lote 2: prosódia expressiva (humor, urgência de alerta, doença) sobre o timbre fixo do cidadão.
            const double urgency = z.alertEventId >= 0 ? 1.0 : (z.helpTarget >= 0 ? 0.6 : 0.0);
            const VoiceProfile vp = voice::expressive(z.voice, z.mood, urgency, z.sickness);
            return voice::synthesize(text, vp, std::clamp(sampleRate, 8000, 48000));
        }
    return {};
}

bool Engine::forceEvent(int type, double x, double y, double intensity) {
    std::lock_guard lk(mu_);
    if (type < 0 || type >= kWeatherEventTypes) return false;
    if (omega_->silentVigil()) return false;   // Vigília Silenciosa: observação pura, sem manipulação
    const double n = world_->side();
    world_->forceEvent(static_cast<WeatherEventType>(type), std::clamp(x, 0.0, n - 1), std::clamp(y, 0.0, n - 1), std::max(0.0, intensity));
    return true;
}

void Engine::trim(TrimLevel level) {
    std::lock_guard lk(mu_);
    plan_ = MemoryTierManager::applyTrim(plan_, level);
    world_->cfg.historyCapacity = std::max<std::uint64_t>(256, plan_.historyCapacity);
    while (world_->history.size() > world_->cfg.historyCapacity) world_->history.pop_front();
    if (!plan_.llmEnabled) world_->setLlm(nullptr);
    if (db_) db_->checkpoint();
}

std::string Engine::planJson(const TierPlan& p) {
    std::ostringstream o;
    o << "{\"tier\":\"" << MemoryTierManager::tierName(p.tier) << "\",\"usableBytes\":" << p.usableBytes << ",\"llmBudgetBytes\":" << p.llmBudgetBytes
      << ",\"simBudgetBytes\":" << p.simBudgetBytes << ",\"historyBudgetBytes\":" << p.historyBudgetBytes << ",\"llmEnabled\":" << (p.llmEnabled ? "true" : "false")
      << ",\"llmModel\":\"" << p.llmModel << "\",\"llmContext\":" << p.llmContext << ",\"llmKvBytes\":" << p.llmKvBytes << ",\"gridSide\":" << p.gridSide
      << ",\"maxCitizens\":" << p.maxCitizens << ",\"historyCapacity\":" << p.historyCapacity << ",\"sqliteCacheKiB\":" << p.sqliteCacheKiB
      << ",\"voiceSampleRate\":" << p.voiceSampleRate << "}";
    return o.str();
}

// ───── Lote 3 ─────
std::string Engine::omegaJson() { std::lock_guard lk(mu_); return omega_->json(*world_); }
std::string Engine::cognitionJson(std::uint32_t id) { std::lock_guard lk(mu_); return omega_->cognitionJson(*world_, id); }

std::string Engine::microscope(int type, int x, int y, std::uint32_t citizenId, double mag) {
    std::lock_guard lk(mu_);
    const auto t = static_cast<omega::SampleType>(std::clamp(type, 0, 3));
    const double m = std::isfinite(mag) ? mag : 400.0;
    return omega_->sample(*world_, t, x, y, citizenId, m, bio_.microscopeMaxOrganisms);
}
std::string Engine::microscopeStep(double dtS) {
    std::lock_guard lk(mu_);
    return omega_->microscopeStep(std::isfinite(dtS) ? dtS : 0.0);
}
void Engine::setSilentVigil(bool on) { std::lock_guard lk(mu_); omega_->setSilentVigil(on); }
bool Engine::silentVigil() { std::lock_guard lk(mu_); return omega_->silentVigil(); }
void Engine::setCamera(int mode, double x, double y, std::uint32_t follow) {
    std::lock_guard lk(mu_);
    omega_->setCamera(std::clamp(mode, 0, 2), std::isfinite(x) ? x : 0.0, std::isfinite(y) ? y : 0.0, follow);
}
std::string Engine::observerJson(double dtS) {
    std::lock_guard lk(mu_);
    return omega_->observerJson(*world_, std::isfinite(dtS) ? dtS : 0.0, gfxPlan_.viewDistanceCells);
}
std::vector<std::int16_t> Engine::renderAudio(int frames, int sr) {
    std::lock_guard lk(mu_);
    return omega_->renderAudio(*world_, std::clamp(frames, 0, 48000 * 4), std::clamp(sr > 0 ? sr : bio_.audioSampleRate, 8000, 48000));
}
std::string Engine::poseJson(std::uint32_t id) { std::lock_guard lk(mu_); return omega_->poseJson(*world_, id); }

std::vector<std::uint8_t> Engine::tlvBytes() {
    std::lock_guard lk(mu_);
    std::vector<tlv::Record> recs = tlv::worldRecords(*world_);
    for (auto& r : omega_->records()) recs.push_back(std::move(r));
    return tlv::encodeFile(recs);
}
bool Engine::saveTlv(const std::string& path, std::string* err) {
    const auto bytes = tlvBytes();
    std::lock_guard lk(mu_);
    return tlv::writeFileAtomic(path, bytes, err);
}
bool Engine::loadTlv(const std::string& path, std::string* err) {
    std::lock_guard lk(mu_);
    const auto bytes = tlv::readFile(path, err);
    if (!bytes) return false;
    const auto recs = tlv::decodeFile(*bytes, err);
    if (!recs) return false;
    if (!tlv::applyWorldRecords(*world_, *recs, err)) return false;
    if (!omega_->applyRecords(*recs)) {
        // Mundo restaurado; camadas Omega ausentes/incompatíveis são reinicializadas a partir dele.
        omega_ = std::make_unique<omega::GiraV10OmegaEngine>(*world_);
        if (err) *err = "mundo restaurado; camadas Omega reinicializadas";
    }
    omega_->rebaseAfterRestore(*world_);
    omega_->strata().recomputeDrainage(*world_);
    gfxFrameCacheTick_ = -1;   // checkpoint pode restaurar outro estado com o mesmo tick simulado.
    ++gfxFrameRevision_;
    installDayHook();
    return true;
}
std::string Engine::tlvPath() { std::lock_guard lk(mu_); return tlvPath_; }

bool Engine::attachGraphicsSurface(void* nativeWindow, int width, int height, const std::string& materialDir) {
    std::lock_guard lk(mu_);
    if (!gfx::filamentAvailable() || !nativeWindow || width <= 0 || height <= 0) return false;
    if (!renderBackend_) renderBackend_ = gfx::createRenderBackend();
    if (!renderBackend_) return false;
    renderBackend_->setMaterialDir(materialDir);
    if (!renderBackend_->attach(nativeWindow, width, height)) {
        renderBackend_->detach();
        renderBackend_.reset();
        return false;
    }
    gfxDistance_ = std::clamp(gfxDistance_, static_cast<float>(world_->side()) * 0.75f,
                              static_cast<float>(world_->side()) * 4.0f);
    renderBackend_->applyPlan(gfxPlan_);
    return true;
}

void Engine::resizeGraphicsSurface(int width, int height) {
    std::lock_guard lk(mu_);
    if (renderBackend_) renderBackend_->resize(width, height);
}

void Engine::detachGraphicsSurface() {
    std::lock_guard lk(mu_);
    if (!renderBackend_) return;
    renderBackend_->detach();
    renderBackend_.reset();
}

void Engine::orbitGraphicsCamera(float yawDelta, float pitchDelta, float zoomDelta) {
    std::lock_guard lk(mu_);
    if (contEnabled_ && japan_) {
        // voo livre: arrastar gira a vista; pinça avança/recua com velocidade proporcional à altura sobre o solo
        if (std::isfinite(yawDelta)) cont_.yaw += std::clamp(static_cast<double>(yawDelta), -1.0, 1.0);
        if (std::isfinite(pitchDelta)) cont_.pitch = std::clamp(cont_.pitch + std::clamp(static_cast<double>(pitchDelta), -1.0, 1.0), -1.45, 1.45);
        if (std::isfinite(zoomDelta) && zoomDelta != 0.0f) {
            const double ground = std::max(0.0, japan_->elevation(cont_.camX, cont_.camY, 2.0));
            const double agl = std::max(1.0, cont_.camZ - ground);
            const double step = std::clamp(static_cast<double>(zoomDelta), -1.0, 1.0) * std::max(15.0, agl * 0.9);
            cont_.camX += std::sin(cont_.yaw) * std::cos(cont_.pitch) * step;
            cont_.camY += std::cos(cont_.yaw) * std::cos(cont_.pitch) * step;
            cont_.camZ += std::sin(cont_.pitch) * step;
            const double g2 = std::max(0.0, japan_->elevation(cont_.camX, cont_.camY, 2.0));
            cont_.camZ = std::clamp(cont_.camZ, g2 + 1.8, 30000.0);
        }
        return;
    }
    if (std::isfinite(yawDelta)) gfxYaw_ += std::clamp(yawDelta, -1.0f, 1.0f);
    if (std::isfinite(pitchDelta)) gfxPitch_ = std::clamp(gfxPitch_ + pitchDelta, 0.18f, 1.38f);
    if (std::isfinite(zoomDelta)) gfxDistance_ *= girassol::dm::exp(-std::clamp(zoomDelta, -1.0f, 1.0f));
    const float side = static_cast<float>(world_->side());
    gfxDistance_ = std::clamp(gfxDistance_, 6.0f, side * 4.0f);
}

void Engine::composeFrame() {
    const std::int64_t tick = world_->tick();
    gfx::FrameData& frame = gfxFrameCache_;
    if (gfxFrameCacheTick_ != tick || frame.side != world_->side()) {
        frame.side = world_->side();
        frame.tick = tick;
        frame.stateRevision = gfxFrameRevision_;
        const std::size_t cells = world_->cells_.size();
        frame.heights.resize(cells);
        frame.biomass.resize(cells);
        frame.water.resize(cells);
        frame.fire.resize(cells);
        frame.faunaDensity.resize(cells);
        frame.structureKind.assign(cells, 0U);
        frame.faunaKind.resize(cells);
        for (std::size_t i = 0; i < cells; ++i) {
            const auto& cell = world_->cells_[i];
            frame.heights[i] = cell.elevation;
            frame.biomass[i] = static_cast<float>(cell.biomass);
            frame.water[i] = cell.terrain == Terrain::Ocean ? 10000.0f :
                (isWater(cell.terrain) ? static_cast<float>(std::max(1.0, cell.surfaceWaterMm)) : 0.0f);
            frame.fire[i] = static_cast<float>(cell.fire);

            double dominant = 0.0;
            int dominantTaxon = 0;
            const bool aquatic = isWater(cell.terrain);
            for (int taxon = 0; taxon < kTaxa; ++taxon) {
                const bool waterTaxon = taxon == static_cast<int>(Taxon::Peixe) ||
                    taxon == static_cast<int>(Taxon::Crustaceo) ||
                    taxon == static_cast<int>(Taxon::Molusco) ||
                    taxon == static_cast<int>(Taxon::Odonato) ||
                    taxon == static_cast<int>(Taxon::Diptero) ||
                    taxon == static_cast<int>(Taxon::Efemeroptero);
                const bool waterBird = taxon == static_cast<int>(Taxon::AveAquatica);
                if (aquatic ? !(waterTaxon || waterBird) : (waterTaxon || waterBird)) continue;
                const double abundance = cell.fauna[static_cast<std::size_t>(taxon)];
                if (abundance > dominant) { dominant = abundance; dominantTaxon = taxon; }
            }
            frame.faunaDensity[i] = static_cast<float>(dominant);
            std::uint8_t kind = 0U;
            if (dominantTaxon == static_cast<int>(Taxon::AveFrugivora) ||
                dominantTaxon == static_cast<int>(Taxon::AveRapina) ||
                dominantTaxon == static_cast<int>(Taxon::AveAquatica)) kind = 1U;
            else if (dominantTaxon == static_cast<int>(Taxon::Reptil) ||
                     dominantTaxon == static_cast<int>(Taxon::Anfibio)) kind = 2U;
            else if (dominantTaxon == static_cast<int>(Taxon::Peixe) ||
                     dominantTaxon == static_cast<int>(Taxon::Crustaceo) ||
                     dominantTaxon == static_cast<int>(Taxon::Molusco)) kind = 3U;
            else if ((dominantTaxon >= static_cast<int>(Taxon::Coleoptero) &&
                      dominantTaxon <= static_cast<int>(Taxon::Anelideo)) ||
                     dominantTaxon == static_cast<int>(Taxon::Odonato) ||
                     dominantTaxon == static_cast<int>(Taxon::Diptero) ||
                     dominantTaxon == static_cast<int>(Taxon::Efemeroptero)) kind = 4U;
            frame.faunaKind[i] = kind;
        }
        for (const auto& structure : world_->structures) {
            if (structure.destroyed || !world_->inBounds(structure.x, structure.y)) continue;
            const std::size_t k = static_cast<std::size_t>(structure.y) * static_cast<std::size_t>(frame.side) +
                                  static_cast<std::size_t>(structure.x);
            frame.structureKind[k] = structure.type == StructureType::Oca ? 1U : 2U;
        }
        gfxFrameCacheTick_ = tick;
    }

    const float center = (static_cast<float>(frame.side) - 1.0f) * 0.5f;
    const int cx = std::clamp(frame.side / 2, 0, frame.side - 1);
    const int cy = std::clamp(frame.side / 2, 0, frame.side - 1);
    const float ground = static_cast<float>(world_->cell(cx, cy).elevation) * 0.004f;
    const float horizontal = gfxDistance_ * girassol::dm::cos(gfxPitch_);
    frame.targetX = center; frame.targetY = center; frame.targetZ = ground;
    frame.cameraX = center + girassol::dm::sin(gfxYaw_) * horizontal;
    frame.cameraY = center + girassol::dm::cos(gfxYaw_) * horizontal;
    frame.cameraZ = ground + gfxDistance_ * girassol::dm::sin(gfxPitch_);
    constexpr double kTau = 6.28318530717958647692;
    const double phase = kTau * static_cast<double>(tick % 24) / 24.0;
    frame.sunElevation = static_cast<float>(girassol::dm::sin(phase - 1.57079632679489661923));
    fillAtmosphere(frame);
    updateContinentalFrame(frame);
}

gfx::ContinentalTier Engine::currentTier() const {
    double ram = static_cast<double>(device_.totalRamBytes) / double(1ULL << 30);
    // a GPU limita o perfil: Adreno 6xx de entrada / Mali-G5x não recebem o perfil alto só pela RAM
    std::string g = gpuRenderer_;
    std::transform(g.begin(), g.end(), g.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    auto has = [&](const char* k) { return g.find(k) != std::string::npos; };
    if (has("adreno") && (has(" 6") || has("(tm) 6") || has(" 5"))) ram = std::min(ram, 5.0);
    if (has("mali-g5") || has("mali-g3") || has("powervr") || has("llvmpipe") || has("swiftshader")) ram = std::min(ram, 5.0);
    if (has("mali-g7") || has("xclipse")) ram = std::min(ram, 10.0);
    const bool throttled = bio_.fidelity <= 2;   // biosfera térmica (MB-v1.0) rebaixou a fidelidade
    return gfx::continentalTierForRam(ram, throttled);
}

void Engine::ensureContinental() {
    if (japan_) return;
    japan_ = std::make_unique<japan::JapanWorld>(world_->cfg.seed);
    meso_ = std::make_unique<meso::MesoscaleWeather>(*japan_, world_->cfg.seed ^ 0xA5A5A5A5ULL);
    // começa no corredor central, perto da baía, olhando para a cordilheira
    const japan::D3 p = japan_->regionAnchor(japan::Biome::CorridorPlain);
    cont_.camX = p.x; cont_.camY = p.y; cont_.camZ = std::max(0.0, japan_->elevation(p.x, p.y, 2.0)) + 45.0;
    cont_.yaw = 5.6; cont_.pitch = -0.06;
    local_ = std::make_unique<phys::LocalPhysics>(*japan_, cont_.camX, cont_.camY, false);
    contLast_ = std::chrono::steady_clock::now();
}

void Engine::updateContinentalFrame(gfx::FrameData& frame) {
    frame.continental = nullptr;
    if (!contEnabled_ || !renderBackend_) return;
    ensureContinental();
    const auto now = std::chrono::steady_clock::now();
    const double dt = std::clamp(std::chrono::duration<double>(now - contLast_).count(), 0.0, 0.25);
    contLast_ = now;
    contAnim_ = contAnimFreeze_ >= 0 ? contAnimFreeze_ : contAnim_ + dt;
    // clima sob a câmera vindo da mesoescala
    const meso::CellState c = meso_->sampleAt(cont_.camX, cont_.camY);
    frame.cloudCover = static_cast<float>(std::clamp(meso_->cloudAt(cont_.camX, cont_.camY), 0.0, 1.0));
    frame.precipitation = static_cast<float>(std::max(0.0, meso_->rainAt(cont_.camX, cont_.camY)));
    frame.humidity = static_cast<float>(std::clamp(satVaporHpaRatio(c.t2, c.td2), 0.0, 1.0));
    double wu = 0, wv = 0, ww = 0; meso_->windAt(cont_.camX, cont_.camY, 10.0, wu, wv, ww);
    frame.windMs = static_cast<float>(std::hypot(wu, wv));
    // o continente fica no hemisfério SUL: o eixo +y do mundo aponta para o sul verdadeiro (espelho N–S exato da física
    // do hemisfério norte em que a geografia e a meteorologia foram construídas) — latitude −20° … −34,4°
    {
        const double lat = -(20.0 + 14.4 * cont_.camY / japan::kDomainM);
        const double lon = kContRefLonDeg + (cont_.camX - japan::kDomainM * 0.5) / (111320.0 * std::cos(lat * astro::kDeg));
        frame.latitudeDeg = static_cast<float>(lat);
        frame.longitudeDeg = lon;
        frame.mirrorNS = true;
        frame.julianDay = julianDayUTLocked(kContRefLonDeg);
        const astro::SkyNow sky = astro::skyNow(frame.julianDay, lat, lon);
        frame.sunElevation = static_cast<float>(std::sin(sky.sun.alt * astro::kDeg));
        frame.tideM = sky.tideM;
        cont_.latDeg = lat; cont_.lonDeg = lon; cont_.mirrorNS = true; cont_.tideM = sky.tideM;
    }
    // física local de 2 km: chuva da mesoescala, insolação, cicatrizes dos tornados
    local_->recenter(cont_.camX, cont_.camY);
    local_->step(dt * 4.0, frame.precipitation, std::clamp(static_cast<double>(frame.sunElevation), 0.0, 1.0) * (1.0 - frame.cloudCover));
    if (std::getenv("GIRASSOL_LOCALDBG")) {
        double su = 0, sm = 0, sw = 0, sd = 0; int n = 0;
        for (int j = -20; j <= 20; j += 4) for (int i = -20; i <= 20; i += 4) { const double x = cont_.camX + i * 20.0, y = cont_.camY + j * 20.0; su += local_->uvAt(x, y); sm += local_->mossAt(x, y); sw += local_->wearAt(x, y); sd += std::fabs(local_->deltaAt(x, y)); ++n; }
        std::fprintf(stderr, "[local] uv %.3f musgo %.3f desgaste %.3f |delta| %.3f\n", su / n, sm / n, sw / n, sd / n);
    }
    // chuva forte também cava ravinas por gotas (orçamento pequeno por quadro: ~45 µs por gota no celular médio)
    if (frame.precipitation > 0.5) {
        const int drops = static_cast<int>(std::clamp(static_cast<double>(frame.precipitation) * 4.0, 2.0, 64.0));
        (void)local_->dropletErosion(drops, ++dropletSeed_);
    }
    for (const auto& e : meso_->active()) if (e.type == meso::EventType::Tornado) {
        std::size_t& done = scarProgress_[e.id];
        if (e.track.size() > done + 1) {
            std::vector<japan::D3> seg(e.track.begin() + static_cast<std::ptrdiff_t>(done ? done - 1 : 0), e.track.end());
            local_->applyScar(seg, std::max(6.0, e.vortex.coreRadius * 0.6), 0.05 + 0.002 * e.vmax);
            done = e.track.size();
        }
    }
    cont_.world = japan_.get(); cont_.weather = meso_.get(); cont_.local = local_.get();
    cont_.timeSec = contAnim_;
    cont_.tier = currentTier();
    frame.continental = &cont_;
}

bool Engine::continentalGoto(int region) {
    std::lock_guard lk(mu_);
    ensureContinental();
    japan::D3 p{};
    double alt = 60.0, yaw = cont_.yaw, pitch = -0.08;
    switch (region) {
        case 0: p = japan_->regionAnchor(japan::Biome::Alpine); alt = 120.0; pitch = 0.02; break;
        case 1: p = japan_->regionAnchor(japan::Biome::CorridorPlain); alt = 1.7; pitch = 0.02; break;   // altura dos olhos no prado
        case 2: p = japan_->regionAnchor(japan::Biome::ShallowBay); alt = 18.0; pitch = -0.12; break;
        case 3: p = japan_->regionAnchor(japan::Biome::SouthTropicalSea); alt = 40.0; break;
        case 4: { const japan::D3 f = japan_->peakLocation(); p = {f.x + 34000.0, f.y - 30000.0, 0}; alt = 350.0; yaw = std::atan2(f.x - p.x, f.y - p.y); pitch = 0.07; break; }   // fora da base do cone (38 km)
        case 5: { const auto& L = japan_->lakes()[1 % japan_->lakes().size()]; p = {L.x + L.radius + 25.0, L.y, 0}; alt = 1.7; yaw = std::atan2(L.x - p.x, L.y - p.y); pitch = -0.04; break; }   // na praia, olhando o lago
        case 6: {
            const meso::SevereEvent* best = nullptr; double bd = 1e18;
            for (const auto& e : meso_->active()) { const double d = std::hypot(e.x - cont_.camX, e.y - cont_.camY); if (d < bd) { bd = d; best = &e; } }
            if (!best) return false;
            const double back = best->type == meso::EventType::Hurricane ? best->eyeRadius * 0.5 : 2500.0;
            p = {best->x - back, best->y - back, 0}; yaw = std::atan2(best->x - p.x, best->y - p.y);
            alt = best->type == meso::EventType::Hurricane ? 900.0 : 60.0; pitch = best->type == meso::EventType::Hurricane ? 0.25 : 0.12;
            break;
        }
        default: return false;
    }
    cont_.camX = p.x; cont_.camY = p.y;
    const double ground = std::max(0.0, japan_->elevation(p.x, p.y, 2.0));
    const double ws = japan_->waterSurface(p.x, p.y);
    cont_.camZ = std::max(ground, std::isfinite(ws) ? ws : ground) + alt;
    cont_.yaw = yaw; cont_.pitch = pitch;
    if (local_) local_->recenter(cont_.camX, cont_.camY);
    return true;
}

void Engine::setContinentalCamera(double x, double y, double z, double yaw, double pitch) {
    std::lock_guard lk(mu_);
    ensureContinental();
    cont_.camX = x; cont_.camY = y; cont_.camZ = z; cont_.yaw = yaw; cont_.pitch = std::clamp(pitch, -1.45, 1.45);
    if (local_) local_->recenter(x, y);
}

void Engine::setGpuRenderer(const std::string& r) { std::lock_guard lk(mu_); gpuRenderer_ = r.substr(0, 128); }

void Engine::stepWeather(double hours) { std::lock_guard lk(mu_); ensureContinental(); meso_->step(hours); }

gfx::ContinentalStats Engine::continentalStats() {
    std::lock_guard lk(mu_);
    return renderBackend_ ? renderBackend_->continentalStats() : gfx::ContinentalStats{};
}

std::string Engine::continentalJson() {
    std::lock_guard lk(mu_);
    ensureContinental();
    const japan::Sample s = japan_->sample(cont_.camX, cont_.camY, 4.0);
    const gfx::ContinentalStats st = renderBackend_ ? renderBackend_->continentalStats() : gfx::ContinentalStats{};
    const gfx::ContinentalTier t = currentTier();
    const meso::CellState c = meso_->sampleAt(cont_.camX, cont_.camY);
    const double raios = meso::lightningAt(meso_->active(), 0.0, cont_.camX, cont_.camY).ratePerMin;   // taxa das tempestades visíveis
    // céu do lugar e do instante
    const double latC = -(20.0 + 14.4 * cont_.camY / japan::kDomainM);
    const double lonC = kContRefLonDeg + (cont_.camX - japan::kDomainM * 0.5) / (111320.0 * std::cos(latC * astro::kDeg));
    const double jdC = julianDayUTLocked(kContRefLonDeg);
    const astro::SkyNow sky = astro::skyNow(jdC, latC, lonC);
    std::ostringstream ceu;
    ceu.precision(4);
    ceu << "{\"lat\":" << latC << ",\"lon\":" << lonC << ",\"solAlt\":" << sky.sun.alt << ",\"solAz\":" << sky.sun.az
        << ",\"luaAlt\":" << sky.moon.alt << ",\"luaAz\":" << sky.moon.az << ",\"fase\":\"" << sky.phase.name << "\",\"iluminada\":" << sky.phase.illuminated
        << ",\"idade\":" << sky.phase.ageDays << ",\"crescente\":" << (sky.phase.waxing ? "true" : "false") << ",\"limbo\":" << sky.phase.brightLimbDeg
        << ",\"mare\":" << sky.tideM << ",\"magLimite\":" << sky.limitingMag << ",\"planetas\":[";
    bool firstP = true;
    for (const auto& pl : astro::planets(jdC)) {
        const astro::Hz h = astro::horizontal(pl.eq, jdC, latC, lonC, true);
        if (h.alt < 0.0 || pl.magnitude > sky.limitingMag) continue;
        ceu << (firstP ? "" : ",") << "{\"nome\":\"" << pl.name << "\",\"alt\":" << h.alt << ",\"az\":" << h.az << ",\"mag\":" << pl.magnitude << "}";
        firstP = false;
    }
    ceu << "],\"destaques\":[";
    const struct { const char* nome; double ra, dec; } dest[] = {{"Cruzeiro do Sul", 187.79, -59.7}, {"Três Marias (Órion)", 83.8, -1.2},
        {"Escorpião (Antares)", 247.35, -26.43}, {"Sírius", 101.29, -16.72}, {"Canopus", 95.99, -52.70}, {"Centro da Via Láctea", 266.40, -28.94},
        {"Grande Nuvem de Magalhães", 80.9, -69.76}};
    bool firstD = true;
    for (const auto& dd : dest) {
        const astro::Hz h = astro::horizontal(astro::precessFromJ2000(dd.ra, dd.dec, jdC), jdC, latC, lonC, true);
        if (h.alt < 5.0) continue;
        ceu << (firstD ? "" : ",") << "{\"nome\":\"" << dd.nome << "\",\"alt\":" << h.alt << ",\"az\":" << h.az << "}";
        firstD = false;
    }
    ceu << "]}";
    std::ostringstream o;
    o.precision(7);
    o << "{\"x\":" << cont_.camX << ",\"y\":" << cont_.camY << ",\"alt\":" << cont_.camZ << ",\"solo\":" << s.elevation
      << ",\"bioma\":\"" << japan::biomeName(s.biome) << "\",\"areaKm2\":" << japan::kTargetLandKm2 << ",\"t2\":" << c.t2 << ",\"cape\":" << c.cape
      << ",\"srh\":" << c.srh << ",\"chuva\":" << meso_->rainAt(cont_.camX, cont_.camY) << ",\"nuvens\":" << meso_->cloudAt(cont_.camX, cont_.camY)
      << ",\"perfil\":\"" << t.name << "\",\"render\":{\"nos\":" << st.nodes << ",\"pendentes\":" << st.nodesPending << ",\"triangulos\":" << st.triangles
      << ",\"arvores\":" << st.trees << ",\"folhas\":" << st.leaves << ",\"grama\":" << st.grassBlades << ",\"detritos\":" << st.debris << ",\"rochas\":" << st.rocks << ",\"estrelas\":" << st.stars << "},\"raiosPorMin\":" << raios << ",\"ceu\":" << ceu.str() << ",\"clima\":" << meso_->json(10) << "}";
    return o.str();
}

bool Engine::renderGraphicsFrame() {
    std::lock_guard lk(mu_);
    if (!renderBackend_) return false;
    composeFrame();
    return renderBackend_->render(gfxFrameCache_);
}

double Engine::julianDayUTLocked(double refLonDeg) const noexcept {
    const double local = astro::julianDay(2026, 1, 1.0) + (world_->cfg.startDayOfYear - 1.0)
                       + (static_cast<double>(world_->tick()) + std::clamp(carry_, 0.0, 0.999)) / 24.0;
    return local - refLonDeg / 360.0;
}

void Engine::fillAtmosphere(gfx::FrameData& frame) {
    frame.hour = static_cast<float>(world_->hourOfDay() + std::clamp(carry_, 0.0, 0.999));
    frame.dayOfYear = static_cast<float>(world_->dayOfYear());
    frame.latitudeDeg = static_cast<float>(world_->cfg.latitudeDeg);
    // céu real (Sol, Lua, estrelas, maré) do mundo-ilha
    frame.longitudeDeg = kIslandLonDeg;
    frame.mirrorNS = false;
    frame.julianDay = julianDayUTLocked(kIslandLonDeg);
    frame.tideM = astro::coastalTideM(frame.julianDay, world_->cfg.latitudeDeg, kIslandLonDeg);
    double cloud = 0, precip = 0;
    for (const auto& c : world_->cells_) { cloud += c.cloudFrac; precip += c.precipMmH; }
    const double n = static_cast<double>(std::max<std::size_t>(1, world_->cells_.size()));
    frame.cloudCover = static_cast<float>(std::clamp(cloud / n, 0.0, 1.0));
    frame.precipitation = static_cast<float>(std::max(0.0, precip / n));
    frame.humidity = static_cast<float>(std::clamp(world_->climate.meanRh, 0.0, 1.0));
    frame.windMs = static_cast<float>(world_->climate.meanWind);
    // linha de neve: onde a temperatura cai a 0 °C pelo gradiente adiabático ambiente
    const double tC = world_->climate.meanT - 273.15;
    frame.snowLine = tC > 0.0 ? static_cast<float>(std::max(300.0, tC / world_->climate.lapseRate)) : 0.0f;
}

bool Engine::attachHeadlessGraphics(int width, int height, const std::string& materialDir) {
    std::lock_guard lk(mu_);
    if (!gfx::filamentAvailable() || width <= 0 || height <= 0) return false;
    if (!renderBackend_) renderBackend_ = gfx::createRenderBackend();
    if (!renderBackend_) return false;
    renderBackend_->setMaterialDir(materialDir);
    if (!renderBackend_->attach(nullptr, width, height)) { renderBackend_->detach(); renderBackend_.reset(); return false; }
    renderBackend_->applyPlan(gfxPlan_);
    return true;
}

bool Engine::captureGraphics(std::vector<std::uint8_t>& rgba, int& width, int& height) {
    std::lock_guard lk(mu_);
    if (!renderBackend_) return false;
    composeFrame();
    return renderBackend_->capture(gfxFrameCache_, rgba, width, height);
}

std::string Engine::graphicsPlanJson(int thermalStatus, bool saver, const std::string& hw, const std::string& model, int hz) {
    std::lock_guard lk(mu_);
    const auto soc = gfx::detectSoc(hw, model, "");
    gfxPlan_ = gfx::planGraphics(device_.totalRamBytes, soc, std::clamp(thermalStatus, 0, 6), saver, std::clamp(hz, 30, 240));
    if (renderBackend_) renderBackend_->applyPlan(gfxPlan_);
    return gfx::planJson(gfxPlan_, soc);
}

std::string Engine::thermalSample(const mb::BiosphereInputs& in) {
    std::lock_guard lk(mu_);
    bio_ = omega_->biosphere().update(in, plan_);
    omega_->cognitionEveryTicks = bio_.cognitionEveryTicks;
    if (!bio_.llmAllowed && world_->llm_) world_->setLlm(nullptr);
    return bio_.json();
}

std::string Engine::evaluateLora(const mb::LoraCandidate& c, double headroom) {
    std::lock_guard lk(mu_);
    const auto d = omega_->loraGate().evaluate(c, plan_, headroom);
    const std::string j = d.json();
    if (db_) {
        try { db_->saveLoraDecision({c.id, c.parentId, c.generation, d.promoted, d.hoeffding, d.kl, c.sizeBytes, j}, world_->tick()); }
        catch (const std::exception& e) { world_->log(LogKind::Rollover, 0, std::string("Falha ao registrar LoRA: ") + e.what()); }
    }
    return j;
}

std::string Engine::evaluateLoraSequential(const mb::LoraCandidate& c, const std::vector<std::uint8_t>& probes, double headroom) {
    std::lock_guard lk(mu_);
    const auto d = omega_->loraGate().evaluateSequential(c, probes, plan_, headroom);
    const std::string j = d.json();
    if (db_) {
        try { db_->saveLoraDecision({c.id, c.parentId, c.generation, d.promoted, d.hoeffding, d.kl, c.sizeBytes, j}, world_->tick()); }
        catch (const std::exception& e) { world_->log(LogKind::Rollover, 0, std::string("Falha ao registrar LoRA: ") + e.what()); }
    }
    return j;
}

} // namespace girassol
