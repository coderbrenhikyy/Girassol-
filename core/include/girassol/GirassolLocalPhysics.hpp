// Projeto Girassol — GirassolLocalPhysics.hpp
// Física contínua numa janela deslizante de 2 km × 2 km ao redor da câmera (256 × 256 células de 7,8 m):
//   • gravidade g = 9,80665 m/s²;
//   • erosão hidráulica da chuva pelo modelo de dutos ("pipe model", Mei, Decaudin & Hu 2007): fluxo virtual entre
//     células, velocidade, capacidade de transporte C = K_c·sen(α)·|v|, erosão/deposição, transporte conservativo do
//     sedimento (acompanha o volume de água que sai pelos dutos) e evaporação;
//   • deslizamento de encostas (erosão térmica) acima do ângulo de repouso de 34°;
//   • erosão por gotas (partículas lagrangianas com inércia, capacidade ∝ velocidade × água × declive e pincel de
//     erosão radial): cava ravinas e sulcos nas encostas e deposita leques aluviais nos vales e margens de lagos;
//   • desgaste mecânico por passos/rodas/tornados (sulcos com bermas de lama, massa conservada);
//   • fotodegradação por radiação UV ao longo dos dias e crescimento de musgo onde é úmido e sombreado.
// As alterações de relevo (delta) são somadas à geografia procedural no renderizador.
#pragma once
#include "girassol/GirassolJapanWorldScale.hpp"

#include <cstdint>
#include <vector>

namespace girassol::phys {

constexpr int kN = 256;
constexpr double kWindowM = 2000.0;
constexpr double kDx = kWindowM / kN;          // 7,8125 m
constexpr double kGravity = 9.80665;
constexpr double kReposeDeg = 34.0;

struct ErosionParams {
    double pipeArea = 20.0;        // A [m²] (seção do duto virtual)
    double capacity = 0.05;        // K_c
    double dissolve = 0.012;       // K_s [1/s]
    double deposit = 0.02;         // K_d [1/s]
    double evaporation = 2e-5;     // K_e [1/s]
    double talusRate = 0.4;        // fração do excesso movida por passo
    double uvRate = 1.0 / (86400.0 * 120.0);   // ~120 dias de sol para desbotar
    double mossRate = 1.0 / (86400.0 * 30.0);  // ~30 dias úmidos para cobrir
    int maxSubsteps = 16;          // orçamento por chamada (tempo real no celular)
};

struct DropletParams {
    double inertia = 0.08;         // fração da direção anterior mantida
    double capacity = 6.0;         // K: capacidade = K · v · água · max(−Δh/Δs, mínimo)
    double minSlope = 0.01;
    double erodeRate = 0.3, depositRate = 0.3;
    double evaporate = 0.015;      // fração da água perdida por passo
    int maxSteps = 64;
    int brushRadius = 2;           // células (pincel de erosão ~15 m)
};
struct DropletStats { double eroded = 0, deposited = 0; int droplets = 0; };   // volumes [m³]

class LocalPhysics {
public:
    LocalPhysics(const japan::JapanWorld& w, double centerX, double centerY, bool closedBoundary = true);

    /// Avança `dtSeconds` (subpassos estáveis internos). rainMmH = chuva, sun = 0..1 (insolação direta).
    void step(double dtSeconds, double rainMmH, double sun);
    /// Processos lentos (dias): UV e musgo por integração exponencial exata, estável para qualquer dt.
    void weathering(double dtSeconds, double rainMmH, double sun);
    /// Move a janela para manter a câmera perto do centro (desloca em células inteiras e amostra só as faixas novas).
    void recenter(double cameraX, double cameraY);

    /// Erosão por `count` gotas de chuva soltas em pontos sorteados da janela (massa conservada: o sedimento que resta
    /// numa gota que para é depositado onde ela parou; a que sai pela borda aberta leva seu sedimento).
    DropletStats dropletErosion(int count, std::uint64_t seed, const DropletParams& p = {});
    void applyWear(double x, double y, double radiusM, double depthM);                         // sulco + bermas
    void applyScar(const std::vector<japan::D3>& track, double halfWidthM, double depthM);      // cicatriz de tornado

    [[nodiscard]] bool contains(double x, double y) const noexcept;
    [[nodiscard]] double heightAt(double x, double y) const noexcept;       // terreno atual (bilinear)
    [[nodiscard]] double deltaAt(double x, double y) const noexcept;        // terreno atual − procedural original
    [[nodiscard]] double waterAt(double x, double y) const noexcept;
    [[nodiscard]] double uvAt(double x, double y) const noexcept;
    [[nodiscard]] double mossAt(double x, double y) const noexcept;
    [[nodiscard]] double wearAt(double x, double y) const noexcept;
    [[nodiscard]] double maxSlopeDeg() const noexcept;

    // diagnósticos de conservação
    [[nodiscard]] double soilVolume() const noexcept;      // Σ (b + s) · dx²
    [[nodiscard]] double waterVolume() const noexcept;     // Σ d · dx²
    [[nodiscard]] double rainAdded() const noexcept { return rainIn_; }
    [[nodiscard]] double evaporated() const noexcept { return evapOut_; }
    [[nodiscard]] double originX() const noexcept { return x0_; }
    [[nodiscard]] double originY() const noexcept { return y0_; }
    ErosionParams params;

private:
    void sampleRows(int i0, int i1, int j0, int j1);
    void subStep(double dt, double rain, double sun);
    void thermal();
    [[nodiscard]] std::size_t at(int i, int j) const noexcept { return static_cast<std::size_t>(j) * kN + static_cast<std::size_t>(i); }
    [[nodiscard]] double bilinear(const std::vector<double>& f, double x, double y) const noexcept;

    const japan::JapanWorld& world_;
    double x0_, y0_;   // canto sudoeste da janela [m]
    bool closed_;
    std::vector<double> b_, base_, d_, s_, fl_, fr_, ft_, fb_, u_, v_, uv_, moss_, wear_;
    double rainIn_ = 0, evapOut_ = 0;
};

} // namespace girassol::phys
