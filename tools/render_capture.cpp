// Projeto Girassol — tools/render_capture.cpp: renderiza o mundo REAL no Filament (Vulkan por software/lavapipe ou GL)
// em uma swapchain headless e grava PPMs. Uso:
//   VK_ICD_FILENAMES=/opt/lavapipe/lvp_icd.json GIRASSOL_GFX_BACKEND=vulkan ./render_capture <materiais> <saida_prefixo> [horas...]
// Cada hora (0..23) avança o mundo até essa hora do dia e captura um quadro.
#include "girassol/engine.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace girassol;

static bool writePpm(const std::string& path, const std::vector<std::uint8_t>& rgba, int w, int h) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; ++i) std::fwrite(&rgba[static_cast<std::size_t>(i) * 4U], 1, 3, f);
    std::fclose(f);
    return true;
}

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "uso: render_capture <dir_materiais> <prefixo> [horas...]\n"); return 2; }
    const std::string mat = argv[1], prefix = argv[2];
    DeviceProfile dev; dev.totalRamBytes = 8ULL << 30; dev.availRamBytes = 5ULL << 30; dev.bigCores = 4; dev.perfFactor = 1.0; dev.lowMemoryFlag = false;
    Engine e(20260101, dev);
    std::printf("mundo %dx%d, população %d\n", e.side(), e.side(), 0);
    if (!e.attachHeadlessGraphics(960, 540, mat)) { std::fprintf(stderr, "attach headless falhou (GIRASSOL_GFX_BACKEND=vulkan|gles?)\n"); return 3; }
    (void)e.graphicsPlanJson(0, false, "qcom", "SM8650", 60);
    std::vector<int> hours;
    for (int i = 3; i < argc; ++i) hours.push_back(std::atoi(argv[i]));
    if (hours.empty()) hours = {12};
    e.setTimeScale(3600.0);
    int idx = 0;
    for (int h : hours) {
        // avança até a hora desejada (1 tick = 1 h)
        int guard = 0;
        while (guard++ < 48) {
            e.catchUp(1.0, 1);
            if (e.snapshotJson(1, 1).find("\"hora\":" + std::to_string(h) + ",") != std::string::npos) break;
        }
        {
            const auto L = e.mapLayers(); double fire = 0, bio = 0, pr = 0, w = 0; float fmax = 0; int n = e.side() * e.side();
            for (int i = 0; i < n; ++i) { fire += L[static_cast<std::size_t>(i) * 8 + 5]; fmax = std::max(fmax, L[static_cast<std::size_t>(i) * 8 + 5]); bio += L[static_cast<std::size_t>(i) * 8 + 1]; pr += L[static_cast<std::size_t>(i) * 8 + 3]; w += L[static_cast<std::size_t>(i) * 8 + 4]; }
            std::printf("hora %d: fogo médio %.4f (máx %.2f) biomassa média %.1f chuva média %.3f\n", h, fire / n, static_cast<double>(fmax), bio / n, pr / n);
        }
        for (float pitch : {0.55f, 0.22f}) {
            e.setGraphicsCamera(0.72f, pitch, pitch > 0.4f ? 70.0f : 28.0f);
            std::vector<std::uint8_t> rgba; int w = 0, hh = 0;
            if (!e.captureGraphics(rgba, w, hh)) { std::fprintf(stderr, "captura falhou (hora %d)\n", h); return 4; }
            const std::string out = prefix + "_h" + std::to_string(h) + (pitch > 0.4f ? "_alto" : "_baixo") + ".ppm";
            if (!writePpm(out, rgba, w, hh)) return 5;
            std::printf("gravado %s (%dx%d)\n", out.c_str(), w, hh);
        }
        ++idx;
    }
    e.detachGraphicsSurface();
    return 0;
}
