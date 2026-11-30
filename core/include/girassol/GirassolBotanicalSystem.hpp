// Projeto Girassol — GirassolBotanicalSystem.hpp
// Vegetação botânica procedural sem copas esféricas: troncos e galhos recursivos (tubos afunilados) cujas bifurcações
// obedecem à Lei de Murray (r_pai³ = Σ r_filho³), comprimentos alométricos (L ∝ r^{2/3}), filotaxia pelo ângulo áureo
// e tropismo; cada folha é um quad individual com textura recortada (alpha) e normal própria. Espécies:
//   • Pinheiro alpino (monopodial, verticilos que encurtam para o topo, tufos de acículas)
//   • Cedro (cônico, ramos pendentes)
//   • Folhosa decídua/subtropical (simpodial, bifurcações sucessivas, copa aberta)
// Também gera tufos de grama curva (lâminas em fita) para instanciar ao redor da câmera, e a mecânica de flexão do
// tronco pela viga de Euler–Bernoulli (deflexão e tensão de ruptura sob o vento dos tornados).
#pragma once
#include <cstdint>
#include <vector>

namespace girassol::bot {

enum class Species : std::uint8_t { AlpinePine = 0, Cedar = 1, Broadleaf = 2 };
[[nodiscard]] const char* speciesName(Species s) noexcept;

struct V3 { float x = 0, y = 0, z = 0; };      // y = cima (convenção do renderizador)
struct Vertex { V3 pos; V3 normal; float u = 0, v = 0; float r = 1, g = 1, b = 1; float sway = 0; };

struct Fork {                                    // registro de cada bifurcação (para validar Murray)
    float parentRadius = 0;
    std::vector<float> childRadii;
};

/// Peso da direção radial da copa nas normais das folhas (0 = cartão plano, 1 = esfera pura).
constexpr float kCrownNormalBlend = 0.75f;

struct TreeModel {
    Species species = Species::Broadleaf;
    float height = 0, crownRadius = 0, trunkRadius = 0;
    std::vector<Vertex> bark;                    // tubos de tronco e galhos (UV cilíndrico para POM da casca)
    std::vector<std::uint32_t> barkIndices;
    std::vector<Vertex> leaves;                  // 4 vértices por folha
    std::vector<std::uint32_t> leafIndices;      // 6 índices por folha (2 triângulos)
    std::vector<Fork> forks;
    std::uint32_t branchCount = 0;
    V3 crownCenter, crownHalf;                   // elipsoide envolvente da copa (normais esféricas das folhas)
    /// Raminhos (quads) — cada um recortado no shader com várias folhas.
    [[nodiscard]] std::uint32_t leafCount() const noexcept { return static_cast<std::uint32_t>(leaves.size() / 4); }
    /// Folhas/acículas individuais desenhadas: 7 por raminho de folhosa, 24 por ramo de conífera.
    [[nodiscard]] std::uint32_t individualLeaves() const noexcept { return leafCount() * (species == Species::Broadleaf ? 7U : 24U); }
};

struct TreeParams {
    Species species = Species::Broadleaf;
    float height = 14.0f;          // m
    int maxDepth = 5;              // níveis de ramificação
    int leavesPerTwig = 10;        // folhas por galho terminal
    int radialSegments = 7;        // lados dos tubos
    float leafScale = 1.0f;        // LOD distante: menos folhas, maiores (cobertura equivalente)
    std::uint32_t seed = 1;
};

[[nodiscard]] TreeModel generateTree(const TreeParams& p);

/// Tufo de grama: `blades` lâminas curvas em fita (3 segmentos cada) num quadrado de lado `size` metros.
struct GrassPatch { std::vector<Vertex> vertices; std::vector<std::uint32_t> indices; std::uint32_t blades = 0; };
[[nodiscard]] GrassPatch generateGrassPatch(std::uint32_t blades, float size, std::uint32_t seed);

// ───── Mecânica de Euler–Bernoulli (tronco como viga em balanço engastada no solo)
struct WoodProperties { double youngModulusPa = 10e9; double modulusOfRupturePa = 70e6; double dragCoeff = 0.6; };
/// Deflexão da ponta [m] sob carga pontual F [N] na altura L [m]: δ = F L³ / (3 E I), I = π r⁴ / 4.
[[nodiscard]] double cantileverTipDeflection(double forceN, double lengthM, double radiusM, double youngPa) noexcept;
struct WindLoad { double force = 0, deflection = 0, bendAngleRad = 0, stressPa = 0; bool snaps = false; };
/// Carga do vento sobre a copa (área frontal), aplicada a 2/3 da altura; σ = M c / I compara com o módulo de ruptura.
[[nodiscard]] WindLoad windOnTrunk(double windMs, double heightM, double trunkRadiusM, double crownAreaM2, const WoodProperties& w = {}) noexcept;

// ───── Rochas/matacões (margens, tálus e campos de lava): icosaedro subdividido cortado por planos de fratura
// (faces planas e arestas vivas, não um elipsoide), com relevo multifractal leve, base achatada enterrada no solo e
// razões de eixo de seixos reais (Zingg). Malha fechada (cada aresta pertence a exatamente 2 triângulos).
struct RockModel {
    std::vector<Vertex> vertices;               // normal por face (sombreamento facetado); cor.a = musgo no topo
    std::vector<std::uint32_t> indices;
    std::vector<V3> cutNormals;                 // normais dos planos de fratura aplicados
    std::vector<float> cutOffsets;
    float radius = 1.0f;                        // raio envolvente
};
[[nodiscard]] RockModel generateBoulder(std::uint32_t seed, int subdivisions = 2, int fractureCuts = 7);

} // namespace girassol::bot
