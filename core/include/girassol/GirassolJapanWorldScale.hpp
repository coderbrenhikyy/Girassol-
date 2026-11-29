// Projeto Girassol — GirassolJapanWorldScale.hpp
// Mundo em escala continental (tamanho do Japão) para a aba Mundo:
//   • domínio oceânico contínuo de 1.600 km × 1.600 km; ilha principal + ilhotas com área total calibrada para
//     ≈ 378.000 km² (extensão ≈ 1.450 km ao longo de um arco SO→NE);
//   • coordenadas globais em double (metros); renderização relativa à câmera (RTE) converte para float só a diferença;
//   • quadtree CDLOD de 16 níveis (espaçamento de vértice de 16,4 km até 0,5 m; nó de 1.048 km até 32 m), restrita
//     (vizinhos diferem no máximo 1 nível) e com saias contra frestas;
//   • 4 regiões climáticas: cordilheira vulcânica/alpina (pico 3.776 m), corredor central de planícies (supercélulas),
//     baías rasas quentes (trombas d'água) e bacia oceânica tropical ao sul (furacões).
// Convenções: x = leste, y = norte (metros, [0, D]); elevação em metros (negativa = fundo do mar).
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace girassol::japan {

constexpr double kDomainM = 1.6e6;            // lado do domínio oceânico [m]
constexpr double kTargetLandKm2 = 378000.0;   // área terrestre alvo (Japão ≈ 377.975 km²)
constexpr double kPeakM = 3776.0;             // pico vulcânico principal (Fuji)
constexpr int kLodLevels = 16;                // níveis CDLOD
constexpr int kNodeGrid = 64;                 // quadrados por lado de cada nó (65×65 vértices + saia)
constexpr double kFinestSpacingM = 0.5;       // espaçamento de vértice no nível mais fino
/// Lado do nó raiz: 0,5 m × 64 × 2^15 = 1.048.576 m (raízes 3×3 cobrem o domínio e o oceano até o horizonte).
constexpr double kRootNodeM = kFinestSpacingM * kNodeGrid * double(1u << (kLodLevels - 1));

struct D3 { double x = 0, y = 0, z = 0; };    // x leste, y norte, z elevação
struct F3 { float x = 0, y = 0, z = 0; };

/// Renderização relativa à câmera: subtrai em double e só então converte para float (sem tremor a 1.450 km).
struct Rte {
    D3 camera;
    [[nodiscard]] F3 rel(const D3& p) const noexcept {
        return {static_cast<float>(p.x - camera.x), static_cast<float>(p.y - camera.y), static_cast<float>(p.z - camera.z)};
    }
};

enum class Biome : std::uint8_t {
    DeepOcean = 0,     // bacia profunda
    SouthTropicalSea,  // pista marítima quente ao sul (furacões)
    Shelf,             // plataforma continental
    ShallowBay,        // 0,5–25 m, quente (trombas d'água)
    Beach,
    CorridorPlain,     // planícies aluviais/vales do corredor central (supercélulas)
    ForestHills,
    Alpine,            // cordilheira > 1.500 m ou encostas > 38°
    Volcanic,          // cones vulcânicos
    Lake,
};
[[nodiscard]] const char* biomeName(Biome b) noexcept;

struct Lake { double x, y, radius, surface, depth; bool volcanic; };

struct Sample {
    double elevation = 0;     // m
    double landness = 0;      // > 0 terra; ≈ distância normalizada à costa
    double spineT = 0;        // posição ao longo do arco [0,1]
    double waterSurface = 0;  // nível da água acima (mar = 0; lago = superfície); NaN se seco
    Biome biome = Biome::DeepOcean;
};

class JapanWorld {
public:
    explicit JapanWorld(std::uint64_t seed = 20260101ULL);

    /// Elevação [m]. `minFeatureM` corta oitavas com comprimento de onda menor (LOD): 0 = detalhe total (~0,5 m).
    [[nodiscard]] double elevation(double x, double y, double minFeatureM = 0.0) const noexcept;
    [[nodiscard]] Sample sample(double x, double y, double minFeatureM = 0.0) const noexcept;
    /// Normal da superfície (diferenças centrais com passo h).
    [[nodiscard]] D3 normal(double x, double y, double h) const noexcept;
    /// Declividade em graus.
    [[nodiscard]] double slopeDeg(double x, double y, double h = 30.0) const noexcept;
    /// Superfície da água: 0 no mar, cota do lago, NaN em terra seca.
    [[nodiscard]] double waterSurface(double x, double y) const noexcept;
    /// Temperatura da superfície do mar [°C] (28,5–31,5 °C na bacia sul; mais fria ao norte).
    [[nodiscard]] double sstC(double x, double y) const noexcept;

    [[nodiscard]] double landAreaKm2(int grid) const;     // integração por amostragem em grade grid×grid
    [[nodiscard]] double seaLevelOffset() const noexcept { return seaOffset_; }
    [[nodiscard]] const std::vector<Lake>& lakes() const noexcept { return lakes_; }
    [[nodiscard]] D3 spinePoint(double t) const noexcept;  // ponto do arco (elevação 0)
    [[nodiscard]] D3 peakLocation() const noexcept { return {fujiX_, fujiY_, kPeakM}; }
    /// Pontos de interesse para navegação: centro de cada região climática.
    [[nodiscard]] D3 regionAnchor(Biome b) const noexcept;
    [[nodiscard]] std::uint64_t seed() const noexcept { return seed_; }

private:
    double landness(double x, double y, double* tOut, double minFeatureM) const noexcept;
    double fbm(double x, double y, double baseWavelength, int octaves, double minFeatureM, std::uint32_t salt) const noexcept;
    double ridged(double x, double y, double baseWavelength, int octaves, double minFeatureM, std::uint32_t salt) const noexcept;
    double grad(double x, double y, std::uint32_t salt) const noexcept;
    void buildSpine();
    void buildDistanceField();
    void calibrateArea();

    std::uint64_t seed_;
    std::vector<D3> spine_;                    // polilinha densa do arco
    std::vector<double> spineS_;               // comprimento acumulado normalizado
    static constexpr int kField = 256;         // campo de distância ao arco (6,25 km/célula)
    std::vector<float> distField_, tField_;
    double halfWidthM_ = 130000.0;
    double seaOffset_ = 0.0;
    double fujiX_ = 0, fujiY_ = 0;
    std::vector<Lake> lakes_;
    std::vector<D3> islets_;                   // (x, y, raio)
};

// ───────────────────────── Quadtree CDLOD ─────────────────────────
struct LodNode {
    double cx = 0, cy = 0;     // centro [m]
    double size = 0;           // lado [m]
    int level = 0;             // 0 = raiz
    [[nodiscard]] double spacing() const noexcept { return size / kNodeGrid; }
};

struct LodSettings {
    int maxLevel = kLodLevels - 1;   // limitado pelo perfil de hardware
    double rangeFactor = 2.0;        // nó subdivide se a câmera estiver a menos de rangeFactor × lado
    int maxNodes = 900;
};

/// Seleciona os nós a desenhar para a câmera (cobertura exata das raízes, sem sobreposição; quadtree restrita).
[[nodiscard]] std::vector<LodNode> selectLod(const D3& camera, const LodSettings& s);
/// Raízes 3×3 centradas no domínio.
[[nodiscard]] std::array<LodNode, 9> lodRoots() noexcept;

} // namespace girassol::japan
