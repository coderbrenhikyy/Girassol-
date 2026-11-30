// Projeto Girassol — tools/render_capture.cpp: renderiza o mundo REAL no Filament (Vulkan por software/lavapipe ou GL)
// em uma swapchain headless e grava PPMs. Uso:
//   VK_ICD_FILENAMES=/opt/lavapipe/lvp_icd.json GIRASSOL_GFX_BACKEND=vulkan ./render_capture <materiais> <saida_prefixo> [horas...]
// Cada hora (0..23) avança o mundo até essa hora do dia e captura um quadro.
#include "girassol/engine.hpp"
#include "girassol/GirassolMesoscaleWeather.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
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

static int continental(const std::string& mat, const std::string& prefix) {
    const char* ramEnv = std::getenv("GIRASSOL_TIER_RAM_GB");
    const unsigned long long ramGb = ramEnv ? std::strtoull(ramEnv, nullptr, 10) : 8ULL;
    DeviceProfile dev; dev.totalRamBytes = ramGb << 30; dev.availRamBytes = (ramGb * 6 / 10) << 30; dev.bigCores = 4; dev.perfFactor = 1.0; dev.lowMemoryFlag = false;
    Engine e(20260101, dev);
    if (!e.attachHeadlessGraphics(960, 540, mat)) { std::fprintf(stderr, "attach headless falhou\n"); return 3; }
    (void)e.graphicsPlanJson(0, false, "mt", "Dimensity 9300", 60);
    e.setTimeScale(3600.0);
    auto toHour = [&](int h) { for (int g = 0; g < 48; ++g) { if (e.snapshotJson(1, 1).find("\"hora\":" + std::to_string(h) + ",") != std::string::npos) break; e.catchUp(1.0, 1); } };
    if (const char* at = std::getenv("GIRASSOL_ANIM_T")) e.setContinentalAnimTime(std::atof(at));   // depuração: relógio fixo
    const char* only = std::getenv("GIRASSOL_SCENE");   // depuração: renderiza só as cenas cujo nome contém este texto
    auto shoot = [&](const std::string& name) {
        if (only) {   // lista separada por vírgulas de nomes exatos
            const std::string list = std::string(",") + only + ",";
            if (list.find("," + name + ",") == std::string::npos) return true;
        }
        gfx::ContinentalStats st;
        for (int f = 0; f < 40; ++f) {   // com GIRASSOL_GFX_SYNC=1 cada quadro carrega todos os nós pendentes
            (void)e.renderGraphicsFrame();
            st = e.continentalStats();
            if (f > 1 && st.nodesPending == 0) break;
        }
        std::vector<std::uint8_t> rgba; int w = 0, h = 0;
        if (!e.captureGraphics(rgba, w, h)) { std::fprintf(stderr, "captura falhou: %s\n", name.c_str()); return false; }
        st = e.continentalStats();
        const std::string out = prefix + "_" + name + ".ppm";
        writePpm(out, rgba, w, h);
        if (FILE* js = std::fopen((prefix + "_" + name + ".json").c_str(), "w")) {
            std::fprintf(js, "{\"nodes\":%d,\"pending\":%d,\"waterNodes\":%d,\"triangles\":%lld,\"trees\":%d,\"leafCards\":%lld,\"leaves\":%lld,\"grass\":%lld,\"debris\":%d,\"rocks\":%d,\"lightning\":%.4f,\"cg\":%d,\"stars\":%d,\"moon\":%d}\n",
                         st.nodes, st.nodesPending, st.waterNodes, st.triangles, st.trees, st.leafCards, st.leaves, st.grassBlades, st.debris, st.rocks, st.lightning, st.lightningCloudToGround ? 1 : 0, st.stars, st.moonVisible ? 1 : 0);
            std::fclose(js);
        }
        std::printf("%-14s nós %d (pend %d, água %d) tri %lld árvores %d raminhos %lld (folhas %lld) grama %lld detritos %d rochas %d raio %.2f%s → %s\n", name.c_str(), st.nodes, st.nodesPending,
                    st.waterNodes, st.triangles, st.trees, st.leafCards, st.leaves, st.grassBlades, st.debris, st.rocks, st.lightning, st.lightningCloudToGround ? " (nuvem-solo)" : "", out.c_str());
        return true;
    };
    std::printf("%s\n", e.continentalJson().substr(0, 220).c_str());
    toHour(17); e.continentalGoto(1); if (!shoot("prado")) return 4;
    toHour(10); e.continentalGoto(2);
    { const std::string jb = e.continentalJson(); const double bx = std::stod(jb.substr(jb.find("\"x\":") + 4)), by = std::stod(jb.substr(jb.find("\"y\":") + 4));
      e.setContinentalCamera(bx, by, 9.0, 0.6, -0.55); }   // olhando para baixo: o fundo raso aparece pela absorção de Beer–Lambert
    if (!shoot("baia")) return 4;
    toHour(17); e.continentalGoto(5); if (!shoot("lago")) return 4;
    toHour(12); e.continentalGoto(4); if (!shoot("fuji")) return 4;
    toHour(11); e.continentalGoto(0); if (!shoot("cordilheira")) return 4;   // paredões triplanares, tálus com matacões
    if (std::getenv("GIRASSOL_ONLY_FUJI")) {
        const std::string jf = e.continentalJson();
        const double fx = std::stod(jf.substr(jf.find("\"x\":") + 4)) - 34000.0, fy = std::stod(jf.substr(jf.find("\"y\":") + 4)) + 30000.0;   // pico
        e.setContinentalCamera(fx - 2600.0, fy - 2600.0, 3500.0, 0.785, -0.05);
        if (!shoot("fuji_perto")) return 4;
        return 0;
    }
    {   // lago visto de cima (verificação da água)
        e.continentalGoto(5);
        const std::string jl = e.continentalJson();
        const double lx = std::stod(jl.substr(jl.find("\"x\":") + 4)), ly = std::stod(jl.substr(jl.find("\"y\":") + 4)), lz = std::stod(jl.substr(jl.find("\"alt\":") + 6));
        e.setContinentalCamera(lx - 2500.0, ly, lz + 1400.0, -1.5708, -1.1);
        if (!shoot("lago_cima")) return 4;
    }
    // tornado EF3 no corredor, 1,5 km à frente da câmera
    toHour(16); e.continentalGoto(1);
    {
        auto* m = e.weatherUnsafe();
        const std::string js = e.continentalJson();
        const double x = std::stod(js.substr(js.find("\"x\":") + 4)), y = std::stod(js.substr(js.find("\"y\":") + 4));
        meso::SevereEvent t; t.type = meso::EventType::Tornado; t.x = x + 1100.0; t.y = y + 900.0; t.vmax = 70.0; t.lifeH = 2.0; t.speed = 0.5;
        t.vortex = meso::BurgersRott::fromVmax(70.0, 140.0, 0.012); m->inject(t);
        e.setContinentalCamera(x - 600.0, y - 700.0, std::max(0.0, std::stod(js.substr(js.find("\"solo\":") + 7))) + 25.0, std::atan2(1700.0, 1600.0), 0.16);
        if (!shoot("tornado")) return 4;
        {   // relâmpago nuvem-solo: procura no processo de Poisson um instante com descarga de retorno à frente da câmera
            const double cx = x - 600.0, cy = y - 700.0, yaw = std::atan2(1700.0, 1600.0);
            double best = -1;
            for (double ts = 0.0; ts < 1200.0 && best < 0; ts += 0.004) {
                const meso::LightningFlash f = meso::lightningAt(m->active(), ts, cx, cy, e.continentalWorld()->seed());
                if (!f.cloudToGround || f.stroke != 0 || f.intensity < 0.3) continue;
                const double ang = std::atan2(f.x - cx, f.y - cy) - yaw, dist = std::hypot(f.x - cx, f.y - cy);
                if (std::fabs(std::remainder(ang, 6.283185307179586)) < 0.35 && dist > 2500.0 && dist < 9000.0) best = ts;
            }
            if (best < 0) { std::fprintf(stderr, "nenhuma descarga nuvem-solo à frente em 20 min\n"); return 4; }
            e.setContinentalAnimTime(best + 0.004);
            if (!shoot("relampago")) return 4;
            e.setContinentalAnimTime(-1);
        }
        // tromba d'água na baía
        e.continentalGoto(2);
        const std::string jb = e.continentalJson();
        const double bx = std::stod(jb.substr(jb.find("\"x\":") + 4)), by = std::stod(jb.substr(jb.find("\"y\":") + 4));
        meso::SevereEvent w; w.type = meso::EventType::Waterspout; w.x = bx + 700.0; w.y = by + 500.0; w.vmax = 31.0; w.lifeH = 2.0; w.speed = 0.3;
        w.vortex = meso::BurgersRott::fromVmax(31.0, 30.0, 0.02); w.sprayHeight = meso::sprayCollarHeight(31.0); m->inject(w);
        e.setContinentalCamera(bx - 300.0, by - 300.0, 25.0, std::atan2(1000.0, 800.0), 0.08);
        if (!shoot("tromba")) return 4;
        // furacão: câmera dentro do olho, olhando a parede do olho
        meso::SevereEvent hu; hu.type = meso::EventType::Hurricane; hu.x = 800e3; hu.y = 220e3; hu.vmax = 62.0; hu.lifeH = 48; hu.rmax = 30e3; hu.eyeRadius = 15e3; hu.outerRadius = 200e3;
        m->inject(hu);
        e.stepWeather(0.01);
        e.setContinentalCamera(800e3 - 4000.0, 220e3, 1200.0, 1.2, 0.18);
        if (!shoot("furacao")) return 4;
    }
    {   // noite estrelada no lago, olhando para o sul verdadeiro (Cruzeiro do Sul, Nuvens de Magalhães)
        toHour(2); e.continentalGoto(5);
        const std::string jl = e.continentalJson();
        const double lx = std::stod(jl.substr(jl.find("\"x\":") + 4)), ly = std::stod(jl.substr(jl.find("\"y\":") + 4)), lz = std::stod(jl.substr(jl.find("\"alt\":") + 6));
        e.setContinentalCamera(lx, ly, lz, 0.0, 0.42);   // yaw 0 = sul verdadeiro (mundo espelhado N–S)
        if (!shoot("noite")) return 4;
        // lua cheia: avança o relógio até a Lua cheia alta no céu e aponta a câmera para ela (azimute real)
        auto num = [](const std::string& js, const char* key) { const auto p = js.find(key); return p == std::string::npos ? -999.0 : std::stod(js.substr(p + std::strlen(key))); };
        for (int k = 0; k < 24 * 24; ++k) {
            const std::string jc = e.continentalJson();
            if (num(jc, "\"iluminada\":") > 0.95 && num(jc, "\"luaAlt\":") > 18.0 && num(jc, "\"solAlt\":") < -12.0) break;
            e.catchUp(1.0, 1);
        }
        const std::string jm = e.continentalJson();
        const double az = num(jm, "\"luaAz\":"), alt = num(jm, "\"luaAlt\":");
        std::printf("lua: alt %.1f° az %.1f° iluminada %.2f fase %s\n", alt, az, num(jm, "\"iluminada\":"),
                    jm.substr(jm.find("\"fase\":\"") + 8, 16).c_str());
        e.setContinentalCamera(lx, ly, lz, (180.0 - az) * 3.14159265358979 / 180.0, alt * 3.14159265358979 / 180.0 * 0.85);
        if (!shoot("lua")) return 4;
    }
    e.detachGraphicsSurface();
    return 0;
}

int main(int argc, char** argv) {
    if (argc >= 4 && std::string(argv[3]) == "--continental") return continental(argv[1], argv[2]);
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
