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

namespace girassol::japan { class JapanWorld; }
namespace girassol::meso { class MesoscaleWeather; }
namespace girassol::phys { class LocalPhysics; }

namespace girassol::gfx {

/// Perfil de hardware do mundo continental (detectado por RAM + GPU via JNI).
struct ContinentalTier {
    const char* name = "8 GB";
    int maxLodLevel = 14;          // 13 = 2 m, 14 = 1 m, 15 = 0,5 m entre vértices
    int meshStride = 1;            // 1 = 64×64 por nó; 2 = 32×32
    double lodRange = 1.6;         // fator de distância do CDLOD
    int instanceBudget = 260000;   // folhas + lâminas de grama instanciadas
    int volumetricSteps = 56;      // passos do raymarching de nuvens
    int pomSteps = 16;             // passos do Parallax Occlusion Mapping
    int shadowMapSize = 2048;
    int shadowCascades = 3;
    bool ssr = true, gtao = true, contactShadows = false;
    bool taa = false;              // anti-aliasing temporal (folhagem e grama sem serrilhado; substitui o FXAA)
    float dynResMin = 0.80f, dynResMax = 1.0f;
    float treeNear = 140.0f, treeFar = 700.0f, grassRadius = 140.0f;
    int bladesPerPatch = 260;
    int maxNodes = 420;            // teto de nós CDLOD (≈ triângulos de terreno)
};
/// 4 GB (Adreno 619 / Moto G62), 8 GB (Exynos/Mali), 12 GB+ (Dimensity/Immortalis).
[[nodiscard]] ContinentalTier continentalTierForRam(double ramGb, bool thermalThrottled = false);

/// Câmera e fontes de dados do mundo continental (a câmera fica em double; o Filament só vê coordenadas relativas).
struct ContinentalView {
    const japan::JapanWorld* world = nullptr;
    const meso::MesoscaleWeather* weather = nullptr;
    const phys::LocalPhysics* local = nullptr;
    double camX = 0, camY = 0, camZ = 0;   // metros (x leste, y norte, z altitude)
    double yaw = 0, pitch = 0;             // rad (yaw 0 = norte, positivo para leste)
    double timeSec = 0;                    // tempo de animação (ondas, vento)
    ContinentalTier tier;
    double latDeg = -27.0, lonDeg = -45.0; // posição geográfica da câmera (hemisfério sul: o mundo é espelhado N–S)
    bool mirrorNS = true;                  // −Z do renderizador = sul verdadeiro
    double tideM = 0;                      // maré costeira no instante [m]
};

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
    // Atmosfera (preenchido pelo Engine a partir do clima do mundo)
    float hour = 12.0f;                // hora local simulada [0,24)
    float cloudCover = 0.0f;           // 0 céu limpo .. 1 encoberto
    float precipitation = 0.0f;        // mm/h médio
    float humidity = 0.5f;             // 0..1
    float windMs = 2.0f;
    float dayOfYear = 15.0f;
    float latitudeDeg = -22.9f;
    double julianDay = 0;              // instante absoluto (UT) para Sol, Lua, estrelas e marés; 0 = usar hora/dia simples
    double longitudeDeg = -43.2;       // leste positivo
    bool mirrorNS = false;             // mundo com −Z = sul verdadeiro (continente espelhado no hemisfério sul)
    double tideM = 0;                  // maré costeira (nível do mar relativo) [m]
    float snowLine = 1e9f;             // elevação [m] acima da qual o terreno recebe neve (1e9 = nunca)
    const ContinentalView* continental = nullptr;   // se presente, renderiza o mundo continental (Japão)
};

/// Estatísticas do último quadro continental (testes e painel Gráficos).
struct ContinentalStats {
    int nodes = 0, nodesPending = 0, waterNodes = 0; long long triangles = 0; long long leaves = 0, leafCards = 0; long long grassBlades = 0;
    int trees = 0; int debris = 0; double nearestWaterDepth = -1;
    int rocks = 0;                                       // matacões instanciados (margens, tálus, lava)
    double lightning = 0, lightningRatePerMin = 0;       // brilho do relâmpago no quadro e taxa das tempestades visíveis
    bool lightningCloudToGround = false;
    int stars = 0;                                       // estrelas/planetas desenhados como sprites
    bool moonVisible = false;
};

/// Modelo de céu procedural (RGB linear relativo: 1.0 ≈ céu azul claro de meio-dia) — compartilhado por Filament
/// (skybox/IBL), testes e ferramentas. Sem dependências além da libm.
struct Vec3f { float x = 0, y = 0, z = 0; };
struct SkySample { float r = 0, g = 0, b = 0; };
struct SunState {
    Vec3f dir;            // vetor unitário PARA a fonte de luz direta (sol de dia; lua ou zênite à noite)
    float elevation = 0;  // sin(altitude) do SOL ∈ [-1,1] (mesmo à noite)
    float lux = 0;        // iluminância direta no solo (0 à noite)
    float r = 1, g = 1, b = 1;   // cor (temperatura) da luz
    bool moon = false;    // true: a luz direta é o luar (ou o céu estrelado, se a lua não está no céu)
    // efemérides reais (sunMoonLight): direções do Sol e da Lua mesmo quando abaixo do horizonte
    bool ephemeris = false;
    Vec3f sunDir, moonDir;
    float moonIllum = 0;  // fração iluminada do disco lunar
    float moonAltDeg = -90;
    float moonSemiDeg = 0.259f;   // semidiâmetro aparente da Lua
};
/// Posição do sol para a hora local (0..24) e dia do ano; latitude em graus (negativa = sul). Modelo simples (testes
/// e mundo-ilha antigo); o renderizador usa sunMoonLight com efemérides de verdade.
[[nodiscard]] SunState sunForHour(double hour, double dayOfYear, double latitudeDeg, float cloudCover);

/// Pontos do céu noturno já projetados no espaço do renderizador: estrelas do catálogo, estrelas tênues e planetas,
/// com brilho (magnitude + extinção atmosférica) e cor (B−V); matriz direção → coordenadas galácticas (Via Láctea).
struct SkyPoint { Vec3f dir; float r = 0, g = 0, b = 0; float mag = 0; float fade = 1; float altDeg = 0; };   // cor normalizada; mag efetiva
struct SkyAstro {
    bool valid = false;
    std::vector<SkyPoint> points;
    float toGalactic[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};   // linhas: (x_g, y_g, z_g) a partir da direção (x, y, z)
    Vec3f lmc, smc, coalsack;                            // Nuvens de Magalhães e Saco de Carvão
    float milkyWayGain = 0;                              // 0 (dia/luar forte) … 1 (céu escuro)
    float limitingMag = 6.5f;
    bool splatPoints = true;                             // false: estrelas desenhadas como sprites (renderizador continental)
};
/// Densidade da camada de cúmulos pintada no céu na direção d (0..1): estrelas e Lua somem atrás dela.
[[nodiscard]] float skyCloudDensity(Vec3f d, float cloudCover);
/// Sol e luar físicos para um instante (dia juliano UT), latitude/longitude e cobertura de nuvens.
/// `mirrorNS`: o eixo −Z do mundo aponta para o sul verdadeiro (continente no hemisfério sul).
[[nodiscard]] SunState sunMoonLight(double jdUT, double latDeg, double lonDeg, float cloudCover, bool mirrorNS);
/// Céu noturno (estrelas, planetas, Via Láctea) para o instante e o observador.
[[nodiscard]] SkyAstro buildSkyAstro(double jdUT, double latDeg, double lonDeg, bool mirrorNS);
/// Radiância do céu na direção d (unitária) — gradiente Rayleigh/Mie simplificado, crepúsculo, nuvens, estrelas.
[[nodiscard]] SkySample skyRadiance(Vec3f d, const SunState& sun, float cloudCover, float humidity);
/// Transmitância de Beer–Lambert da água (mesmos coeficientes de girassol_ocean_lake.mat, m⁻¹: R 0,45, G 0,065, B 0,028)
/// para um caminho de luz de `pathM` metros: T = e^{−σ·L}.
[[nodiscard]] SkySample waterTransmittance(double pathM) noexcept;
/// Cor do horizonte (usada pela névoa de perspectiva aérea).
[[nodiscard]] SkySample skyHorizon(const SunState& sun, float cloudCover, float humidity);
/// Cubemap RGB float de lado `size` (6 faces consecutivas, ordem +X −X +Y −Y +Z −Z, convenção OpenGL).
/// `irradiance`=true devolve a convolução com o lóbulo de cosseno (iluminação difusa ambiente, E/π).
[[nodiscard]] std::vector<float> skyCubemap(int size, const SunState& sun, float cloudCover, float humidity, bool irradiance,
                                            const SkyAstro* astro = nullptr);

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
    /// Ferramenta de teste: renderiza `f` e devolve a imagem RGBA8 (linha 0 = topo). false se não suportado (Null/NOOP).
    virtual bool capture(const FrameData& f, std::vector<std::uint8_t>& rgba, int& width, int& height) { (void)f; (void)rgba; (void)width; (void)height; return false; }
    [[nodiscard]] virtual ContinentalStats continentalStats() const { return {}; }
};
/// Filament se compilado com GIRASSOL_WITH_FILAMENT; caso contrário um backend nulo que só valida dados.
[[nodiscard]] std::unique_ptr<IRenderBackend> createRenderBackend();
[[nodiscard]] bool filamentAvailable() noexcept;

} // namespace girassol::gfx
