// Projeto Girassol — graphics_continental.hpp (interno): cena continental no Google Filament.
#pragma once
#if defined(GIRASSOL_WITH_FILAMENT)
#include "girassol/graphics.hpp"

#include <memory>
#include <string>

namespace filament { class Engine; class Scene; class Camera; class View; }

namespace girassol::gfx {

struct SunState;
struct SkyAstro;

class ContinentalScene {
public:
    ContinentalScene(filament::Engine& engine, filament::Scene& scene, const std::string& materialDir);
    ~ContinentalScene();
    ContinentalScene(const ContinentalScene&) = delete;
    ContinentalScene& operator=(const ContinentalScene&) = delete;

    /// Atualiza tudo para o quadro: CDLOD, uploads da thread de trabalho, transformações RTE, vegetação instanciada,
    /// água, partículas e nuvens. A câmera do Filament fica na origem olhando pela direção (yaw, pitch).
    void update(const ContinentalView& v, filament::Camera& camera, const SunState& sun, float cloudCover, float rainMmH);
    /// Céu noturno: estrelas e planetas como sprites (nullptr = dia, sem estrelas). Chamado quando o céu é regenerado.
    void setStars(const SkyAstro* sky, float cloudCover);
    /// Tamanho da tela e campo de visão vertical (sprites de estrelas com ~1,5 pixel).
    void setViewport(int width, int height, double fovDeg);
    /// Bloqueia até a fila de chunks esvaziar (ferramentas/testes): devolve false se o tempo-limite estourar.
    bool waitIdle(int maxMilliseconds);
    [[nodiscard]] ContinentalStats stats() const noexcept;
    [[nodiscard]] bool ok() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

} // namespace girassol::gfx
#endif
