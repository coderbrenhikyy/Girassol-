// Projeto Girassol — proctex.hpp: texturas PBR procedurais (zero assets), geradas na CPU e periódicas (sem emendas).
// Adaptado do documento "Arquitetura Fotorrealista Google Filament" (gerador de rocha e casca), com correções:
// cadeia de mips gerada com a flag de uso correta no upload e empacotamento em 2 texturas por material
// (limite de samplers do OpenGL ES 3.0).
#pragma once
#include <cstdint>
#include <vector>

namespace girassol::gfx {

enum class ProcSurface : std::uint8_t { Rock = 0, Bark = 1 };

/// Duas imagens RGBA8 de lado `res`:
///  • albedo: RGB = cor (sRGB), A = altura (0..255)
///  • detail: R,G = normal tangente XY codificada (0.5 = plano), B = oclusão ambiente, A = rugosidade
struct ProcTexture {
    std::uint32_t res = 0;
    std::vector<std::uint8_t> albedo, detail;
};

[[nodiscard]] ProcTexture synthesizeSurface(ProcSurface kind, std::uint32_t res);

} // namespace girassol::gfx
