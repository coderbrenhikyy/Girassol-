// Projeto Girassol — proctex.hpp: texturas PBR procedurais (zero assets), geradas na CPU e periódicas (sem emendas).
// Adaptado do documento "Arquitetura Fotorrealista Google Filament" (gerador de rocha e casca), com correções:
// cadeia de mips gerada com a flag de uso correta no upload e empacotamento em 2 texturas por material
// (limite de samplers do OpenGL ES 3.0).
#pragma once
#include <cstdint>
#include <vector>

namespace girassol::gfx {

/// Rock: fBm + fraturas celulares (Worley F2−F1: fissuras finas e nítidas). Bark: sulcos verticais.
/// (Os seixos de margem são celulares no próprio shader do terreno: sem texturas extras.)
enum class ProcSurface : std::uint8_t { Rock = 0, Bark = 1 };

/// Ruído celular de Worley periódico: distâncias ao 1º e 2º ponto mais próximos (em unidades de célula).
struct Worley { float f1 = 0, f2 = 0; };
[[nodiscard]] Worley tileWorley(float u, float v, int cells, std::uint32_t salt = 0) noexcept;

/// Duas imagens RGBA8 de lado `res`:
///  • albedo: RGB = cor (sRGB), A = altura (0..255)
///  • detail: R,G = normal tangente XY codificada (0.5 = plano), B = oclusão ambiente, A = rugosidade
struct ProcTexture {
    std::uint32_t res = 0;
    std::vector<std::uint8_t> albedo, detail;
};

[[nodiscard]] ProcTexture synthesizeSurface(ProcSurface kind, std::uint32_t res);

} // namespace girassol::gfx
