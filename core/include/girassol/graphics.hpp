// Projeto Girassol v3.1.0 — graphics.hpp (Lote 3)
// Pipeline gráfico adaptativo: detecção de SoC (Snapdragon/Exynos/MediaTek/Tensor), plano gráfico
// por RAM (2/4/8/12+ GB, SEM teto de 4 GB) e estado térmico, GiraSuperResolution (espacial, inspirado
// em FSR 1 EASU+RCAS) e GiraFrameGen (interpolação bidirecional com compensação de movimento).
// Backend Google Filament opcional (GIRASSOL_WITH_FILAMENT) — ver graphics_filament.cpp.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace girassol::gfx {

enum class SocVendor : std::uint8_t { Desconhecido = 0, Snapdragon, Exynos, MediaTek, Tensor, Unisoc, Kirin };
enum class GpuFamily : std::uint8_t { Desconhecida = 0, Adreno, Mali, Immortalis, Xclipse, PowerVR };

struct SocInfo {
    SocVendor vendor = SocVendor::Desconhecido;
    GpuFamily gpu = GpuFamily::Desconhecida;
    std::string marketing;        // ex.: "Snapdragon 8 Gen 3"
    int perfClass = 2;            // 0 (entrada) .. 5 (topo)
    bool vulkanPreferred = true;  // Mali antigos e drivers problemáticos → OpenGL ES
};
[[nodiscard]] const char* vendorName(SocVendor v) noexcept;
[[nodiscard]] const char* gpuName(GpuFamily g) noexcept;
/// Interpreta Build.HARDWARE / Build.SOC_MODEL / Build.SOC_MANUFACTURER / ro.board.platform.
[[nodiscard]] SocInfo detectSoc(const std::string& hardware, const std::string& socModel, const std::string& manufacturer);

enum class Upscaler : std::uint8_t { Nenhum = 0, GsrEspacial, GsrTemporal };
struct GraphicsPlan {
    std::string tierName;
    double ramGb = 0;
    double renderScale = 1.0;     // fração da resolução nativa renderizada
    Upscaler upscaler = Upscaler::Nenhum;
    bool frameGen = false;        // GiraFrameGen 2×
    int targetFps = 30;
    int viewDistanceCells = 16;
    int particleBudget = 2000;
    double vegetationDensity = 0.3;
    int shadowMapSize = 512;
    int msaa = 1;
    int maxLights = 4;
    int textureBudgetMB = 128;
    double bloom = 0.5, halation = 0.3, grain = 0.25;   // efeitos de película (Lote 4 refina)
    int thermalStatus = 0;
};
[[nodiscard]] const char* upscalerName(Upscaler u) noexcept;
/// Plano gráfico. thermalStatus segue PowerManager.THERMAL_STATUS_* (0 nenhum .. 6 desligamento).
/// Teorema T22: cada campo numérico "de qualidade" é não-decrescente em ramBytes e não-crescente em thermalStatus.
[[nodiscard]] GraphicsPlan planGraphics(std::uint64_t ramBytes, const SocInfo& soc, int thermalStatus, bool batterySaver, int refreshHz);
[[nodiscard]] std::string planJson(const GraphicsPlan& p, const SocInfo& soc);

/// Imagem RGB float linear [0,1], linha a linha.
struct Image {
    int w = 0, h = 0;
    std::vector<float> px;   // 3*w*h
    Image() = default;
    Image(int W, int H, float fill = 0.f) : w(W), h(H), px(static_cast<std::size_t>(3 * W * H), fill) {}
    [[nodiscard]] float at(int x, int y, int c) const noexcept;   // clamp-to-edge
    float& ref(int x, int y, int c) noexcept { return px[static_cast<std::size_t>(3 * (y * w + x) + c)]; }
};

/// GiraSuperResolution espacial. Passo 1 (EASU-like): reconstrução Lanczos-2 anisotrópica orientada pela
/// direção do gradiente de luma, com clamp ao mín/máx dos 4 vizinhos mais próximos (sem ringing — Teorema T23).
/// Passo 2 (RCAS-like): nitidez adaptativa limitada pelo contraste local. sharpness ∈ [0,1].
[[nodiscard]] Image superResolve(const Image& in, int outW, int outH, double sharpness);
[[nodiscard]] Image bilinear(const Image& in, int outW, int outH);
[[nodiscard]] Image rcas(const Image& in, double sharpness);

/// Campo de movimento por pixel (deslocamento de A para B, em pixels).
struct MotionField { int w = 0, h = 0; std::vector<float> dx, dy; };
/// GiraFrameGen: quadro intermediário em t ∈ (0,1). Amostra A em p − t·m e B em p + (1−t)·m; onde a
/// consistência direta/inversa falha (oclusão), usa o quadro mais próximo no tempo.
[[nodiscard]] Image interpolateFrame(const Image& a, const Image& b, const MotionField& m, double t);
/// Estima movimento por block matching (SAD) — referência de CPU para testes e fallback.
[[nodiscard]] MotionField estimateMotion(const Image& a, const Image& b, int block, int radius);
[[nodiscard]] double psnr(const Image& a, const Image& b);

/// Backend de renderização. Implementações: Null (testes/CI) e Filament (opcional, Android).
struct FrameData {
    int side = 0;
    std::int64_t tick = 0;             // tick simulado: evita re-upload de buffers sem mudança física
    std::uint64_t stateRevision = 0;     // muda após restauração TLV mesmo se o tick coincidir
    std::vector<float> heights;      // side*side, metros
    std::vector<float> biomass;      // side*side
    std::vector<float> water;        // side*side
    std::vector<float> fire;         // side*side
    std::vector<float> faunaDensity; // densidade ecológica dominante por célula
    std::vector<std::uint8_t> faunaKind; // 0 mamífero, 1 ave, 2 réptil/anfíbio, 3 peixe, 4 invertebrado
    std::vector<std::uint8_t> structureKind; // 0 vazio, 1 oca, 2 casa
    float cameraX = 0, cameraY = 0, cameraZ = 0, targetX = 0, targetY = 0, targetZ = 0;
    float sunElevation = 0.5f;
};
class IRenderBackend {
public:
    virtual ~IRenderBackend() = default;
    [[nodiscard]] virtual const char* name() const = 0;
    virtual bool attach(void* nativeWindow, int width, int height) = 0;
    virtual void applyPlan(const GraphicsPlan& p) = 0;
    virtual bool render(const FrameData& f) = 0;
    virtual void detach() = 0;
    [[nodiscard]] virtual std::uint64_t framesRendered() const = 0;
    /// Diretório com os materiais compilados (*.filamat, gerados por `matc` no CI). Padrão: ignorado.
    virtual void setMaterialDir(const std::string& dir) { (void)dir; }
    /// Redimensiona a superfície (rotação/multi-janela). Padrão: ignorado.
    virtual void resize(int width, int height) { (void)width; (void)height; }
};
/// Filament se compilado com GIRASSOL_WITH_FILAMENT; caso contrário um backend nulo que só valida dados.
[[nodiscard]] std::unique_ptr<IRenderBackend> createRenderBackend();
[[nodiscard]] bool filamentAvailable() noexcept;

} // namespace girassol::gfx
