// Projeto Girassol v3.1.0 — graphics.cpp (Lote 3)
// Detecção de SoC, plano gráfico adaptativo (RAM 2/4/8/12/16/24+ GB × térmico), GiraSuperResolution e GiraFrameGen.
#include "girassol/detmath.hpp"
#include "girassol/graphics.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <sstream>

namespace girassol::gfx {

const char* vendorName(SocVendor v) noexcept {
    switch (v) {
        case SocVendor::Snapdragon: return "Snapdragon"; case SocVendor::Exynos: return "Exynos";
        case SocVendor::MediaTek: return "MediaTek"; case SocVendor::Tensor: return "Tensor";
        case SocVendor::Unisoc: return "Unisoc"; case SocVendor::Kirin: return "Kirin"; default: return "Desconhecido";
    }
}
const char* gpuName(GpuFamily g) noexcept {
    switch (g) {
        case GpuFamily::Adreno: return "Adreno"; case GpuFamily::Mali: return "Mali"; case GpuFamily::Immortalis: return "Immortalis";
        case GpuFamily::Xclipse: return "Xclipse"; case GpuFamily::PowerVR: return "PowerVR"; default: return "Desconhecida";
    }
}
const char* upscalerName(Upscaler u) noexcept {
    switch (u) { case Upscaler::GsrEspacial: return "GSR-Espacial"; case Upscaler::GsrTemporal: return "GSR-Temporal"; default: return "Nenhum"; }
}

namespace {
std::string lower(std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }
bool has(const std::string& s, const char* k) { return s.find(k) != std::string::npos; }
/// Extrai o primeiro inteiro após o prefixo (ex.: "sm8650" → 8650). -1 se ausente.
int numberAfter(const std::string& s, const char* prefix) {
    const auto p = s.find(prefix);
    if (p == std::string::npos) return -1;
    std::size_t i = p + std::char_traits<char>::length(prefix);
    while (i < s.size() && (s[i] == ' ' || s[i] == '-' || s[i] == '_')) ++i;
    int v = 0, digits = 0;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])) && digits < 6) { v = v * 10 + (s[i] - '0'); ++i; ++digits; }
    return digits ? v : -1;
}
} // namespace

SocInfo detectSoc(const std::string& hardware, const std::string& socModel, const std::string& manufacturer) {
    const std::string all = lower(hardware + " " + socModel + " " + manufacturer);
    SocInfo s;
    // Snapdragon: SMxxxx / codinomes de plataforma (kona=865, lahaina=888, taro=8g1, kalama=8g2, pineapple=8g3, sun=8 Elite)
    if (has(all, "qcom") || has(all, "qualcomm") || has(all, "snapdragon") || numberAfter(all, "sm") > 0 || has(all, "sdm") ||
        has(all, "kona") || has(all, "lahaina") || has(all, "taro") || has(all, "kalama") || has(all, "pineapple")) {
        s.vendor = SocVendor::Snapdragon; s.gpu = GpuFamily::Adreno;
        int n = numberAfter(all, "sm");
        if (has(all, "pineapple")) n = 8650; else if (has(all, "kalama")) n = 8550; else if (has(all, "taro")) n = 8450;
        else if (has(all, "lahaina")) n = 8350; else if (has(all, "kona")) n = 8250;
        if (n >= 8750) { s.perfClass = 5; s.marketing = "Snapdragon 8 Elite"; }
        else if (n >= 8650) { s.perfClass = 5; s.marketing = "Snapdragon 8 Gen 3"; }
        else if (n >= 8550) { s.perfClass = 5; s.marketing = "Snapdragon 8 Gen 2"; }
        else if (n >= 8450) { s.perfClass = 4; s.marketing = "Snapdragon 8 Gen 1"; }
        else if (n >= 8350) { s.perfClass = 4; s.marketing = "Snapdragon 888"; }
        else if (n >= 8150) { s.perfClass = 3; s.marketing = "Snapdragon 855/865"; }
        else if (n >= 7000) { s.perfClass = 3; s.marketing = "Snapdragon 7-series"; }
        else if (n >= 6000) { s.perfClass = 1; s.marketing = "Snapdragon 6-series"; }
        else if (n >= 4000) { s.perfClass = 0; s.marketing = "Snapdragon 4-series"; }
        else { s.perfClass = 2; s.marketing = "Snapdragon"; }
        return s;
    }
    if (has(all, "exynos") || has(all, "s5e") || has(all, "universal") || has(all, "samsung")) {
        s.vendor = SocVendor::Exynos;
        int n = numberAfter(all, "exynos");
        if (n < 0) { const int u = numberAfter(all, "s5e"); if (u > 0) n = (u >= 9945) ? 2400 : (u >= 9925 ? 2200 : (u >= 9840 ? 2100 : 1380)); }
        if (n < 0) n = numberAfter(all, "universal");
        if (n >= 2200 && n < 3000) { s.gpu = GpuFamily::Xclipse; s.perfClass = n >= 2400 ? 5 : 4; s.marketing = "Exynos " + std::to_string(n); }
        else if (n >= 2100 && n < 3000) { s.gpu = GpuFamily::Mali; s.perfClass = 3; s.marketing = "Exynos 2100"; }
        else if (n >= 1000 && n < 2000) { s.gpu = GpuFamily::Mali; s.perfClass = n >= 1380 ? 2 : 1; s.marketing = "Exynos " + std::to_string(n); }
        else if (n >= 9000) { s.gpu = GpuFamily::Mali; s.perfClass = 2; s.marketing = "Exynos " + std::to_string(n); }
        else { s.gpu = GpuFamily::Mali; s.perfClass = 1; s.marketing = "Exynos"; s.vulkanPreferred = false; }
        return s;
    }
    if (has(all, "mediatek") || has(all, "dimensity") || has(all, "helio") || numberAfter(all, "mt") >= 6000) {
        s.vendor = SocVendor::MediaTek; s.gpu = GpuFamily::Mali;
        const int n = numberAfter(all, "mt");
        if (n >= 6989) { s.gpu = GpuFamily::Immortalis; s.perfClass = 5; s.marketing = "Dimensity 9300+"; }
        else if (n >= 6985) { s.gpu = GpuFamily::Immortalis; s.perfClass = 5; s.marketing = "Dimensity 9200"; }
        else if (n >= 6983) { s.perfClass = 4; s.marketing = "Dimensity 9000"; }
        else if (n >= 6891) { s.perfClass = 3; s.marketing = "Dimensity 1200/8100"; }
        else if (n >= 6877) { s.perfClass = 2; s.marketing = "Dimensity 900"; }
        else if (n >= 6833) { s.perfClass = 1; s.marketing = "Dimensity 700"; }
        else { s.perfClass = 0; s.marketing = "Helio"; s.vulkanPreferred = false; }
        return s;
    }
    if (has(all, "tensor") || has(all, "gs101") || has(all, "gs201") || has(all, "zuma") || has(all, "google")) {
        s.vendor = SocVendor::Tensor; s.gpu = GpuFamily::Mali;
        s.perfClass = has(all, "zuma") ? 4 : 3; s.marketing = has(all, "zumapro") ? "Tensor G4" : (has(all, "zuma") ? "Tensor G3" : "Tensor");
        return s;
    }
    if (has(all, "unisoc") || has(all, "spreadtrum") || has(all, "ums")) { s.vendor = SocVendor::Unisoc; s.gpu = GpuFamily::Mali; s.perfClass = 0; s.marketing = "Unisoc"; s.vulkanPreferred = false; return s; }
    if (has(all, "kirin") || has(all, "hisilicon")) { s.vendor = SocVendor::Kirin; s.gpu = GpuFamily::Mali; s.perfClass = 3; s.marketing = "Kirin"; return s; }
    s.marketing = "SoC desconhecido"; s.perfClass = 1;
    return s;
}

GraphicsPlan planGraphics(std::uint64_t ramBytes, const SocInfo& soc, int thermalStatus, bool batterySaver, int refreshHz) {
    GraphicsPlan p;
    const double gb = std::max(0.5, static_cast<double>(ramBytes) / 1073741824.0);
    p.ramGb = gb;
    p.thermalStatus = std::clamp(thermalStatus, 0, 6);
    p.tierName = gb < 3.0 ? "2GB" : gb < 6.0 ? "4GB" : gb < 10.0 ? "8GB" : gb < 14.0 ? "12GB" : gb < 20.0 ? "16GB" : "24GB+";
    // Escore de RAM contínuo e não-decrescente; satura em 24 GB, mas distância de visão continua a crescer (sem teto de 4 GB).
    const double sRam = std::clamp((girassol::dm::log2(gb) - 1.0) / (girassol::dm::log2(24.0) - 1.0), 0.0, 1.0);
    static constexpr std::array<double, 7> kThermal = {1.0, 1.0, 0.85, 0.70, 0.50, 0.35, 0.20};
    const double fT = kThermal[static_cast<std::size_t>(p.thermalStatus)];
    const double fSaver = batterySaver ? 0.7 : 1.0;
    const double fPerf = 0.6 + 0.08 * std::clamp(soc.perfClass, 0, 5);
    const double s = std::clamp(sRam * fT * fSaver * fPerf, 0.0, 1.0);
    const int hz = std::clamp(refreshHz, 30, 165);

    p.renderScale = 0.5 + 0.5 * s;
    p.targetFps = std::min(hz, s > 0.75 ? 60 : (s > 0.40 ? 45 : 30));
    p.viewDistanceCells = static_cast<int>(std::lround((8.0 + 6.0 * girassol::dm::log2(gb)) * (0.4 + 0.6 * fT * fSaver)));
    p.viewDistanceCells = std::clamp(p.viewDistanceCells, 6, 160);
    p.particleBudget = static_cast<int>(std::lround(500.0 + 19500.0 * s));
    p.vegetationDensity = 0.15 + 0.85 * s;
    p.shadowMapSize = s > 0.8 ? 2048 : (s > 0.5 ? 1024 : (s > 0.25 ? 512 : 256));
    p.msaa = s > 0.85 ? 4 : (s > 0.55 ? 2 : 1);
    p.maxLights = 2 + static_cast<int>(std::floor(14.0 * s));
    p.textureBudgetMB = static_cast<int>(std::lround(std::min(gb * 1024.0 * 0.06, 2048.0) * fT * fSaver));
    p.upscaler = p.renderScale >= 0.99 ? Upscaler::Nenhum : (soc.perfClass >= 3 && s > 0.45 ? Upscaler::GsrTemporal : Upscaler::GsrEspacial);
    // Frame generation: só faz sentido com folga de GPU modesta e tela >= 60 Hz; desliga sob estresse térmico grave.
    p.frameGen = hz >= 60 && p.targetFps < hz && p.thermalStatus <= 3 && soc.perfClass >= 2;
    p.bloom = 0.55; p.halation = 0.35; p.grain = 0.22;
    return p;
}

std::string planJson(const GraphicsPlan& p, const SocInfo& soc) {
    std::ostringstream o;
    o.setf(std::ios::fixed); o.precision(3);
    o << "{\"tier\":\"" << p.tierName << "\",\"ramGb\":" << p.ramGb << ",\"soc\":\"" << soc.marketing << "\",\"vendor\":\"" << vendorName(soc.vendor)
      << "\",\"gpu\":\"" << gpuName(soc.gpu) << "\",\"perfClass\":" << soc.perfClass << ",\"vulkan\":" << (soc.vulkanPreferred ? "true" : "false")
      << ",\"renderScale\":" << p.renderScale << ",\"upscaler\":\"" << upscalerName(p.upscaler) << "\",\"frameGen\":" << (p.frameGen ? "true" : "false")
      << ",\"targetFps\":" << p.targetFps << ",\"viewDistance\":" << p.viewDistanceCells << ",\"particles\":" << p.particleBudget
      << ",\"vegetation\":" << p.vegetationDensity << ",\"shadowMap\":" << p.shadowMapSize << ",\"msaa\":" << p.msaa << ",\"maxLights\":" << p.maxLights
      << ",\"textureMB\":" << p.textureBudgetMB << ",\"bloom\":" << p.bloom << ",\"halation\":" << p.halation << ",\"grain\":" << p.grain
      << ",\"thermalStatus\":" << p.thermalStatus << ",\"filament\":" << (filamentAvailable() ? "true" : "false") << "}";
    return o.str();
}

// ───────────── imagens ─────────────
float Image::at(int x, int y, int c) const noexcept {
    x = std::clamp(x, 0, w - 1); y = std::clamp(y, 0, h - 1);
    return px[static_cast<std::size_t>(3 * (y * w + x) + c)];
}

namespace {
float luma(const Image& im, int x, int y) noexcept { return 0.2126f * im.at(x, y, 0) + 0.7152f * im.at(x, y, 1) + 0.0722f * im.at(x, y, 2); }
double lanczos2(double r) noexcept {
    if (r < 1e-9) return 1.0;
    if (r >= 2.0) return 0.0;
    const double a = 3.14159265358979323846 * r;
    return 2.0 * girassol::dm::sin(a) * girassol::dm::sin(a / 2.0) / (a * a);
}
float sampleBilinear(const Image& im, double x, double y, int c) noexcept {
    const double fx = std::floor(x), fy = std::floor(y);
    const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
    const double tx = x - fx, ty = y - fy;
    const double a = im.at(x0, y0, c) * (1 - tx) + im.at(x0 + 1, y0, c) * tx;
    const double b = im.at(x0, y0 + 1, c) * (1 - tx) + im.at(x0 + 1, y0 + 1, c) * tx;
    return static_cast<float>(a * (1 - ty) + b * ty);
}
} // namespace

Image bilinear(const Image& in, int outW, int outH) {
    Image o(outW, outH);
    const double sx = static_cast<double>(in.w) / outW, sy = static_cast<double>(in.h) / outH;
    for (int y = 0; y < outH; ++y)
        for (int x = 0; x < outW; ++x)
            for (int c = 0; c < 3; ++c) o.ref(x, y, c) = sampleBilinear(in, (x + 0.5) * sx - 0.5, (y + 0.5) * sy - 0.5, c);
    return o;
}

Image rcas(const Image& in, double sharpness) {
    Image o(in.w, in.h);
    const double sh = std::clamp(sharpness, 0.0, 1.0);
    constexpr double kLimit = 0.25 - 1.0 / 16.0;   // RCAS_LIMIT do FSR 1
    for (int y = 0; y < in.h; ++y)
        for (int x = 0; x < in.w; ++x) {
            double lobe = 0.0;
            {
                double lobeMax = -1e9;
                for (int c = 0; c < 3; ++c) {
                    const double n = in.at(x, y - 1, c), s = in.at(x, y + 1, c), e = in.at(x + 1, y, c), wv = in.at(x - 1, y, c);
                    const double mn = std::min({n, s, e, wv}), mx = std::max({n, s, e, wv});
                    const double hitMin = mn / (4.0 * mx + 1e-9);
                    const double hitMax = (1.0 - mx) / (4.0 * mn - 4.0 - 1e-9);
                    lobeMax = std::max(lobeMax, std::max(-hitMin, hitMax));
                }
                lobe = std::max(-kLimit, std::min(lobeMax, 0.0)) * sh;
            }
            for (int c = 0; c < 3; ++c) {
                const double ctr = in.at(x, y, c);
                const double n = in.at(x, y - 1, c), s = in.at(x, y + 1, c), e = in.at(x + 1, y, c), wv = in.at(x - 1, y, c);
                const double sum = n + s + e + wv;
                // T23: além do limite de [0,1] do RCAS original, a saída é presa à envoltória local da cruz
                // (centro + 4 vizinhos) — realça bordas sem criar halo/ringing além dos valores existentes.
                const double lo = std::min({ctr, n, s, e, wv}), hi = std::max({ctr, n, s, e, wv});
                o.ref(x, y, c) = static_cast<float>(std::clamp((lobe * sum + ctr) / (4.0 * lobe + 1.0), std::max(0.0, lo), std::min(1.0, hi)));
            }
        }
    return o;
}

Image superResolve(const Image& in, int outW, int outH, double sharpness) {
    Image o(outW, outH);
    const double sx = static_cast<double>(in.w) / outW, sy = static_cast<double>(in.h) / outH;
    for (int y = 0; y < outH; ++y)
        for (int x = 0; x < outW; ++x) {
            const double srcX = (x + 0.5) * sx - 0.5, srcY = (y + 0.5) * sy - 0.5;
            const int bx = static_cast<int>(std::floor(srcX)), by = static_cast<int>(std::floor(srcY));
            // gradiente de luma no quad 2×2 mais próximo (diferenças centrais médias)
            double gx = 0, gy = 0;
            for (int j = 0; j <= 1; ++j)
                for (int i = 0; i <= 1; ++i) {
                    gx += 0.5 * (luma(in, bx + i + 1, by + j) - luma(in, bx + i - 1, by + j));
                    gy += 0.5 * (luma(in, bx + i, by + j + 1) - luma(in, bx + i, by + j - 1));
                }
            const double len = girassol::dm::hypot(gx, gy);
            const double nx = len > 1e-6 ? gx / len : 1.0, ny = len > 1e-6 ? gy / len : 0.0;
            const double edge = std::clamp(len * 2.0, 0.0, 1.0);
            const double stretchAlong = 1.0 / (1.0 + edge);   // kernel mais largo ao longo da borda
            double acc[3] = {0, 0, 0}, wsum = 0;
            for (int j = -1; j <= 2; ++j)
                for (int i = -1; i <= 2; ++i) {
                    if ((i == -1 || i == 2) && (j == -1 || j == 2)) continue;   // 12 taps (sem cantos), como no EASU
                    const double dx = bx + i - srcX, dy = by + j - srcY;
                    const double across = dx * nx + dy * ny, along = -dx * ny + dy * nx;
                    const double r = girassol::dm::hypot(across, along * stretchAlong);
                    const double wgt = lanczos2(r);
                    wsum += wgt;
                    for (int c = 0; c < 3; ++c) acc[c] += wgt * in.at(bx + i, by + j, c);
                }
            for (int c = 0; c < 3; ++c) {
                const double q00 = in.at(bx, by, c), q10 = in.at(bx + 1, by, c), q01 = in.at(bx, by + 1, c), q11 = in.at(bx + 1, by + 1, c);
                const double mn = std::min({q00, q10, q01, q11}), mx = std::max({q00, q10, q01, q11});
                const double v = std::abs(wsum) > 1e-6 ? acc[c] / wsum : sampleBilinear(in, srcX, srcY, c);
                o.ref(x, y, c) = static_cast<float>(std::clamp(v, mn, mx));   // deringing (Teorema T23)
            }
        }
    return sharpness > 0.0 ? rcas(o, sharpness) : o;
}

Image interpolateFrame(const Image& a, const Image& b, const MotionField& m, double t) {
    Image o(a.w, a.h);
    t = std::clamp(t, 0.0, 1.0);
    const bool hasMotion = m.w == a.w && m.h == a.h && m.dx.size() == static_cast<std::size_t>(a.w * a.h);
    for (int y = 0; y < a.h; ++y)
        for (int x = 0; x < a.w; ++x) {
            const std::size_t k = static_cast<std::size_t>(y * a.w + x);
            const double mx = hasMotion ? m.dx[k] : 0.0, my = hasMotion ? m.dy[k] : 0.0;
            float pa[3], pb[3]; double diff = 0;
            for (int c = 0; c < 3; ++c) {
                pa[c] = sampleBilinear(a, x - t * mx, y - t * my, c);
                pb[c] = sampleBilinear(b, x + (1 - t) * mx, y + (1 - t) * my, c);
                diff += std::abs(pa[c] - pb[c]);
            }
            const bool occluded = diff > 0.3;   // inconsistência direta/inversa → oclusão
            for (int c = 0; c < 3; ++c)
                o.ref(x, y, c) = occluded ? (t < 0.5 ? pa[c] : pb[c]) : static_cast<float>((1 - t) * pa[c] + t * pb[c]);
        }
    return o;
}

MotionField estimateMotion(const Image& a, const Image& b, int block, int radius) {
    MotionField m; m.w = a.w; m.h = a.h;
    m.dx.assign(static_cast<std::size_t>(a.w * a.h), 0.f); m.dy.assign(m.dx.size(), 0.f);
    block = std::max(2, block); radius = std::clamp(radius, 0, 16);
    for (int by = 0; by < a.h; by += block)
        for (int bx = 0; bx < a.w; bx += block) {
            double best = 1e30; int bdx = 0, bdy = 0;
            for (int dy = -radius; dy <= radius; ++dy)
                for (int dx = -radius; dx <= radius; ++dx) {
                    double sad = 0;
                    for (int y = by; y < std::min(by + block, a.h); ++y)
                        for (int x = bx; x < std::min(bx + block, a.w); ++x) sad += std::abs(luma(a, x, y) - luma(b, x + dx, y + dy));
                    sad += 1e-6 * (dx * dx + dy * dy);   // desempate: menor deslocamento
                    if (sad < best) { best = sad; bdx = dx; bdy = dy; }
                }
            for (int y = by; y < std::min(by + block, a.h); ++y)
                for (int x = bx; x < std::min(bx + block, a.w); ++x) {
                    m.dx[static_cast<std::size_t>(y * a.w + x)] = static_cast<float>(bdx);
                    m.dy[static_cast<std::size_t>(y * a.w + x)] = static_cast<float>(bdy);
                }
        }
    return m;
}

double psnr(const Image& a, const Image& b) {
    if (a.w != b.w || a.h != b.h || a.px.empty()) return 0.0;
    double mse = 0;
    for (std::size_t i = 0; i < a.px.size(); ++i) { const double d = a.px[i] - b.px[i]; mse += d * d; }
    mse /= static_cast<double>(a.px.size());
    return mse <= 1e-20 ? 200.0 : 10.0 * girassol::dm::log10(1.0 / mse);
}

// ───────────── backend nulo (CI/host) ─────────────
#if !defined(GIRASSOL_WITH_FILAMENT)
namespace {
class NullBackend final : public IRenderBackend {
public:
    const char* name() const override { return "null"; }
    bool attach(void*, int width, int height) override { attached_ = width > 0 && height > 0; return attached_; }
    void applyPlan(const GraphicsPlan& p) override { plan_ = p; }
    bool render(const FrameData& f) override {
        const std::size_t n = static_cast<std::size_t>(f.side) * static_cast<std::size_t>(f.side);
        if (!attached_ || f.side <= 0 || f.heights.size() != n) return false;
        // Backend Null and Filament enforce the same optional fauna-buffer contract.
        if ((!f.faunaDensity.empty() && f.faunaDensity.size() != n) ||
            (!f.faunaKind.empty() && f.faunaKind.size() != n) ||
            (!f.structureKind.empty() && f.structureKind.size() != n)) return false;
        for (float h : f.heights) if (!std::isfinite(h)) return false;
        ++frames_; return true;
    }
    void detach() override { attached_ = false; }
    std::uint64_t framesRendered() const override { return frames_; }
private:
    bool attached_ = false; GraphicsPlan plan_; std::uint64_t frames_ = 0;
};
} // namespace
std::unique_ptr<IRenderBackend> createRenderBackend() { return std::make_unique<NullBackend>(); }
bool filamentAvailable() noexcept { return false; }
#endif

} // namespace girassol::gfx
