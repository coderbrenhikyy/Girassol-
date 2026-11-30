// Projeto Girassol v3.1.0 — engine.hpp
// Fachada thread-safe: World + plano de memória + SQLite WAL + LLM local opcional + voz PT-BR.
#pragma once
#include "girassol/GirassolJapanWorldScale.hpp"
#include "girassol/GirassolLocalPhysics.hpp"
#include "girassol/GirassolMesoscaleWeather.hpp"
#include "girassol/graphics.hpp"
#include "girassol/llm_bridge.hpp"
#include "girassol/memory_tier_manager.hpp"
#include "girassol/omega.hpp"
#include "girassol/persistence.hpp"
#include "girassol/voice_ptbr.hpp"
#include "girassol/world.hpp"

#include <algorithm>
#include <chrono>
#include <unordered_map>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <vector>

namespace girassol {

class Engine {
public:
    Engine(std::uint64_t seed, const DeviceProfile& device);
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    /// Avança n ticks (1 h cada). Retorna a população viva.
    int step(int ticks);
    /// Lote 2 — relógio contínuo: converte segundos reais decorridos em ticks via escala de tempo
    /// (simSeg/realSeg, padrão 60 ⇒ 1 h simulada a cada 60 s reais), acumulando a fração em `carry`.
    /// Limita a maxTicks por chamada (sem travar a UI após o app ficar fechado). Retorna ticks executados.
    int catchUp(double elapsedRealSec, int maxTicks);
    void setTimeScale(double simSecondsPerRealSecond);
    [[nodiscard]] double timeScale();
    /// Grava incrementalmente + snapshot e faz checkpoint do WAL (chamar em onPause/onStop do serviço).
    void flush();
    [[nodiscard]] std::string citizenDetailJson(std::uint32_t id);
    [[nodiscard]] int lastIncrementalRows();
    [[nodiscard]] std::string snapshotJson(int maxCitizens, int maxLines);
    [[nodiscard]] std::vector<float> mapLayers();
    [[nodiscard]] int side();
    [[nodiscard]] std::uint64_t stateHash();
    /// Abre SQLite WAL; cada fim de dia é gravado transacionalmente.
    void openDatabase(const std::string& path);
    /// Carrega modelo GGUF (se compilado com llama.cpp). Falha => fallback determinístico.
    bool setLlmModel(const std::string& ggufPath, int nCtx, int nThreads, std::string* err);
    /// Pendência A: varre <modelsDir>/*.gguf (fora do APK), valida o cabeçalho GGUF, escolhe o maior modelo
    /// que cabe no orçamento do tier (0 = 2 GB … 3 = 12 GB+) e o carrega via llama.cpp (mmap). O fallback
    /// simbólico só é usado quando não há nenhum .gguf utilizável no disco. Retorna JSON de diagnóstico.
    [[nodiscard]] std::string autoloadModel(const std::string& modelsDir, int nThreads);
    /// PCM16 da fala do cidadão (vazio se mudo ou inexistente).
    [[nodiscard]] std::vector<std::int16_t> synthesize(std::uint32_t citizenId, const std::string& text, int sampleRate);
    bool forceEvent(int type, double x, double y, double intensity);
    void trim(TrimLevel level);
    [[nodiscard]] const TierPlan& plan() const noexcept { return plan_; }
    [[nodiscard]] static std::string planJson(const TierPlan& p);

    // ───── Lote 3: GiraV10OmegaEngine (exposto SOMENTE na aba Mundo) ─────
    [[nodiscard]] std::string omegaJson();
    [[nodiscard]] std::string cognitionJson(std::uint32_t citizenId);
    /// type: 0 água, 1 solo, 2 sangue, 3 tecido. Limite de organismos vem do GirassolBiosphereController.
    [[nodiscard]] std::string microscope(int type, int x, int y, std::uint32_t citizenId, double magnification);
    [[nodiscard]] std::string microscopeStep(double dtS);
    /// Vigília Silenciosa: câmera autônoma por saliência e modo SOMENTE LEITURA (forceEvent bloqueado).
    void setSilentVigil(bool on);
    [[nodiscard]] bool silentVigil();
    void setCamera(int mode, double x, double y, std::uint32_t follow);
    [[nodiscard]] std::string observerJson(double dtS);
    [[nodiscard]] std::vector<std::int16_t> renderAudio(int frames, int sampleRate);
    [[nodiscard]] std::string poseJson(std::uint32_t citizenId);
    /// Checkpoint binário determinístico TLV+CRC32 (mundo + Omega). Complementa o SQLite WAL.
    bool saveTlv(const std::string& path, std::string* err);
    bool loadTlv(const std::string& path, std::string* err);
    [[nodiscard]] std::vector<std::uint8_t> tlvBytes();
    /// Plano gráfico adaptativo (RAM 2/4/8/12+ GB sem teto de 4 GB, SoC, estado térmico).
    [[nodiscard]] std::string graphicsPlanJson(int thermalStatus, bool batterySaver, const std::string& hardware, const std::string& socModel, int refreshHz);
    bool attachGraphicsSurface(void* nativeWindow, int width, int height, const std::string& materialDir);
    void resizeGraphicsSurface(int width, int height);
    void detachGraphicsSurface();
    [[nodiscard]] bool renderGraphicsFrame();
    /// Ferramentas/testes: superfície sem janela (swapchain headless) e captura RGBA8 do quadro (precisa de
    /// GIRASSOL_GFX_BACKEND=vulkan|gles; senão o backend é NOOP e a captura devolve false).
    bool attachHeadlessGraphics(int width, int height, const std::string& materialDir);
    [[nodiscard]] bool captureGraphics(std::vector<std::uint8_t>& rgba, int& width, int& height);
    // ───── Mundo continental (tamanho do Japão) da aba Mundo ─────
    /// Liga/desliga o mundo continental no 3D (padrão: ligado). Criado sob demanda (geografia + meteorologia + física local).
    void setContinental(bool on) { std::lock_guard lk(mu_); contEnabled_ = on; }
    /// Leva a câmera a uma região: 0 cordilheira, 1 corredor de planícies, 2 baía rasa, 3 mar tropical do sul, 4 vulcão,
    /// 5 lago cristalino, 6 evento severo ativo mais próximo (tornado/tromba/furacão). Devolve false se não houver destino.
    bool continentalGoto(int region);
    /// Posição, bioma, clima sob a câmera, eventos ativos/histórico, estatísticas de render e perfil de hardware (JSON).
    [[nodiscard]] std::string continentalJson();
    /// Câmera do mundo continental em double (testes/ferramentas).
    /// Ferramentas/testes: fixa o relógio de animação do mundo continental (ondas, vento, relâmpagos). t < 0 libera.
    void setContinentalAnimTime(double t) noexcept { contAnimFreeze_ = t; if (t >= 0) contAnim_ = t; }
    void setContinentalCamera(double x, double y, double z, double yaw, double pitch);
    /// GL_RENDERER do aparelho (ajusta o perfil 4/8/12 GB: GPUs de entrada não recebem o perfil alto só pela RAM).
    void setGpuRenderer(const std::string& renderer);
    /// Avança a meteorologia de mesoescala sem avançar o mundo (testes).
    void stepWeather(double hours);
    [[nodiscard]] meso::MesoscaleWeather* weatherUnsafe() { return meso_.get(); }
    [[nodiscard]] const japan::JapanWorld* continentalWorld() const noexcept { return japan_.get(); }
    [[nodiscard]] gfx::ContinentalStats continentalStats();
    void setGraphicsCamera(float yaw, float pitch, float distance) { std::lock_guard lk(mu_); gfxYaw_ = yaw; gfxPitch_ = std::clamp(pitch, 0.05f, 1.5f); gfxDistance_ = std::max(2.0f, distance); }
    void orbitGraphicsCamera(float yawDelta, float pitchDelta, float zoomDelta);
    /// Amostra térmica/energética → decisão do GirassolBiosphereController (fidelidade, cadência da cognição...).
    [[nodiscard]] std::string thermalSample(const mb::BiosphereInputs& in);
    /// Portão MB-v1.0 de promoção de LoRA descendente (registra a decisão no SQLite se aberto).
    [[nodiscard]] std::string evaluateLora(const mb::LoraCandidate& c, double thermalHeadroomC);
    /// Pendência D: portão sequencial anytime-valid (para cedo por aceitação ou futilidade).
    [[nodiscard]] std::string evaluateLoraSequential(const mb::LoraCandidate& c, const std::vector<std::uint8_t>& probes, double thermalHeadroomC);
    [[nodiscard]] std::string tlvPath();
    // acesso para testes de integração (sem lock: usar só em thread única)
    [[nodiscard]] World& worldUnsafe() noexcept { return *world_; }
    [[nodiscard]] omega::GiraV10OmegaEngine& omegaUnsafe() noexcept { return *omega_; }

private:
    std::mutex mu_;
    DeviceProfile device_;
    TierPlan plan_;
    std::unique_ptr<World> world_;
    std::unique_ptr<Database> db_;
    std::unique_ptr<omega::GiraV10OmegaEngine> omega_;
    void composeFrame();
    void ensureContinental();
    void updateContinentalFrame(gfx::FrameData& frame);
    [[nodiscard]] gfx::ContinentalTier currentTier() const;
    void fillAtmosphere(gfx::FrameData& frame);
    gfx::GraphicsPlan gfxPlan_;
    gfx::FrameData gfxFrameCache_;
    std::int64_t gfxFrameCacheTick_ = -1;
    std::uint64_t gfxFrameRevision_ = 0;
    std::unique_ptr<gfx::IRenderBackend> renderBackend_;
    std::unique_ptr<japan::JapanWorld> japan_;
    std::unique_ptr<meso::MesoscaleWeather> meso_;
    std::unique_ptr<phys::LocalPhysics> local_;
    gfx::ContinentalView cont_;
    bool contEnabled_ = true;
    std::chrono::steady_clock::time_point contLast_{};
    double contAnim_ = 0, contAnimFreeze_ = -1;
    /// Dia juliano (UT) do relógio do mundo: hora local média no meridiano `refLonDeg`; o mundo começa em 2026, no dia
    /// `startDayOfYear` às 0h. Usa a fração de hora acumulada (céu contínuo entre os ticks).
    [[nodiscard]] double julianDayUTLocked(double refLonDeg) const noexcept;
    static constexpr double kIslandLonDeg = -43.2;    // mundo-ilha: Rio de Janeiro
    static constexpr double kContRefLonDeg = -45.0;   // continente: meridiano de referência do relógio (UTC−3)
    std::string gpuRenderer_;
    std::unordered_map<std::uint32_t, std::size_t> scarProgress_;
    std::uint64_t dropletSeed_ = 0;
    float gfxYaw_ = 0.72f;
    float gfxPitch_ = 0.62f;
    float gfxDistance_ = 64.0f;
    mb::BiosphereDecision bio_;
    std::string tlvPath_;
    void installDayHook();
    double timeScale_ = 60.0;
    double carry_ = 0.0;
    int lastIncremental_ = 0;
    void stepLocked(int ticks);
};

} // namespace girassol
