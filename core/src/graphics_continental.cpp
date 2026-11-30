// Projeto Girassol — graphics_continental.cpp
// Cena continental (mundo do tamanho do Japão) no Google Filament:
//   • terreno CDLOD (quadtree restrita) com saias; vértices relativos ao centro do nó e transformação do nó calculada em
//     double relativa à câmera (RTE) — a câmera do Filament fica na origem;
//   • chunks gerados numa thread de trabalho (amostragem procedural + delta da física local) e enviados à GPU no quadro;
//   • água por nó (mar com maré de tempestade, lagos) com profundidade real por vértice para Beer–Lambert;
//   • árvores (3 espécies × 2 LOD) e grama instanciadas pela GPU (getInstanceIndex + textura RGBA32F por instância);
//   • detritos/spray dos vórtices como partículas instanciadas; nuvens volumétricas numa caixa ao redor da câmera.
#if defined(GIRASSOL_WITH_FILAMENT)
#include "graphics_continental.hpp"

#include "girassol/GirassolAstronomy.hpp"
#include "girassol/GirassolBotanicalSystem.hpp"
#include "girassol/GirassolJapanWorldScale.hpp"
#include "girassol/GirassolLocalPhysics.hpp"
#include "girassol/GirassolMesoscaleWeather.hpp"
#include "girassol/proctex.hpp"

#include <filament/Box.h>
#include <filament/Camera.h>
#include <filament/Engine.h>
#include <filament/IndexBuffer.h>
#include <filament/LightManager.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderableManager.h>
#include <filament/Scene.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <filament/TransformManager.h>
#include <filament/VertexBuffer.h>
#include <geometry/SurfaceOrientation.h>
#include <math/half.h>
#include <math/mat4.h>
#include <math/quat.h>
#include <math/vec2.h>
#include <math/vec3.h>
#include <math/vec4.h>
#include <utils/EntityManager.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace girassol::gfx {
namespace {
using namespace filament;
using namespace filament::math;

std::vector<std::uint8_t> readFile(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}
template <class T> backend::BufferDescriptor owned(std::vector<T>&& v) {
    auto* heap = new std::vector<T>(std::move(v));
    return backend::BufferDescriptor(heap->data(), heap->size() * sizeof(T),
        [](void*, size_t, void* user) { delete static_cast<std::vector<T>*>(user); }, heap);
}
template <class T> Texture::PixelBufferDescriptor ownedPixels(std::vector<T>&& v, Texture::Format f, Texture::Type t) {
    auto* heap = new std::vector<T>(std::move(v));
    return Texture::PixelBufferDescriptor(heap->data(), heap->size() * sizeof(T), f, t,
        [](void*, size_t, void* user) { delete static_cast<std::vector<T>*>(user); }, heap);
}
inline std::uint64_t nodeKey(int level, double cx, double cy, double size) {
    const auto ix = static_cast<std::int64_t>(std::floor((cx - (japan::kDomainM * 0.5 - 1.5 * japan::kRootNodeM)) / size));
    const auto iy = static_cast<std::int64_t>(std::floor((cy - (japan::kDomainM * 0.5 - 1.5 * japan::kRootNodeM)) / size));
    return (static_cast<std::uint64_t>(level) << 58) ^ (static_cast<std::uint64_t>(ix & 0x1FFFFFFF) << 29) ^ static_cast<std::uint64_t>(iy & 0x1FFFFFFF);
}

struct TVtx { float3 pos{}; short4 tan{}; float2 uv{}; std::uint8_t col[4]{}; half4 cust = half4(half(0.0f)); };   // 40 bytes
struct WVtx { float3 pos{}; short4 tan{}; float2 uv{}; half4 cust = half4(half(0.0f)); };                       // 36 bytes

/// Instantâneo (cópia) dos campos da física local para a thread de trabalho — sem corrida de dados.
struct LocalSnap {
    double x0 = 0, y0 = 0; bool valid = false;
    std::vector<float> delta, moss, uv, wear;
    float at(const std::vector<float>& f, double x, double y) const {
        if (!valid) return 0.f;
        const double fx = (x - x0) / phys::kDx - 0.5, fy = (y - y0) / phys::kDx - 0.5;
        if (fx < 0 || fy < 0 || fx > phys::kN - 1.001 || fy > phys::kN - 1.001) return 0.f;
        const int i = static_cast<int>(fx), j = static_cast<int>(fy);
        const float a = static_cast<float>(fx - i), b = static_cast<float>(fy - j);
        auto F = [&](int ii, int jj) { return f[static_cast<std::size_t>(jj) * phys::kN + static_cast<std::size_t>(ii)]; };
        return (F(i, j) * (1 - a) + F(i + 1, j) * a) * (1 - b) + (F(i, j + 1) * (1 - a) + F(i + 1, j + 1) * a) * b;
    }
};
struct SurgeSrc { double x, y, surge, rmax; };

struct Job { std::uint64_t key; japan::LodNode node; int res; std::shared_ptr<const LocalSnap> snap; std::vector<SurgeSrc> surge; };
struct Built {
    std::uint64_t key; japan::LodNode node; int res;
    std::vector<TVtx> terr; std::vector<WVtx> water;
    float minY = 0, maxY = 0; bool hasWater = false, sea = false; double centerDepth = -1;
};

struct Chunk {
    std::uint64_t key = 0; japan::LodNode node; int res = 0;
    VertexBuffer* vb = nullptr; VertexBuffer* wvb = nullptr;
    utils::Entity e{}, we{};
    float minY = 0, maxY = 0; bool inScene = false, sea = false; std::uint64_t lastFrame = 0;
};

struct InstancedSet {   // um renderable instanciado + textura de dados por instância
    VertexBuffer* vb = nullptr; IndexBuffer* ib = nullptr; std::uint32_t indexCount = 0;
    MaterialInstance* mi = nullptr; Texture* data = nullptr; int capacity = 0;
    utils::Entity e{}; int count = 0; std::uint32_t perInstanceLeaves = 0; bool isLeaves = false;
};
}

struct ContinentalScene::Impl {
    Engine& engine; Scene& scene; std::string dir;
    Material* matTerrain = nullptr; Material* matLeaves = nullptr; Material* matWater = nullptr; Material* matParticles = nullptr; Material* matClouds = nullptr;
    MaterialInstance* miTerrain = nullptr; MaterialInstance* miWater = nullptr; MaterialInstance* miParticles = nullptr; MaterialInstance* miClouds = nullptr;
    Texture* rockA = nullptr; Texture* rockD = nullptr; Texture* barkA = nullptr; Texture* barkD = nullptr;
    Texture* noise3d = nullptr; Texture* coverage = nullptr;
    std::unordered_map<int, IndexBuffer*> terrIb, waterIb;   // por resolução
    std::unordered_map<int, std::uint32_t> terrIbCount, waterIbCount;
    std::unordered_map<std::uint64_t, Chunk> chunks;
    std::uint64_t frame = 0;
    // thread de trabalho
    std::thread worker; std::mutex mu; std::condition_variable cv; bool quit = false;
    std::deque<Job> jobs; std::deque<Built> done; std::unordered_set<std::uint64_t> queued;
    std::atomic<int> busy{0};
    const japan::JapanWorld* world = nullptr;
    std::shared_ptr<LocalSnap> snap; double snapTime = -1e9;
    // vegetação
    InstancedSet treeBark[3][2], treeLeaves[3][2], grass;
    bot::TreeModel models[3][2];
    // rochas/matacões: 2 formas × 2 LOD (fraturas de 320 e 80 triângulos)
    InstancedSet rocks[2][2]; bot::RockModel rockModels[2][2]; int rocksPlaced = 0;
    Texture* dummyInst = nullptr;
    // relâmpago: luz direcional de clarão (sem sombra), brilho/posição do processo de Poisson do núcleo
    utils::Entity flashLight{}; meso::LightningFlash flash;
    // canal nuvem-solo: fita emissiva em ziguezague (3 vértices por ponto: borda, eixo, borda)
    static constexpr int kBoltMain = 65, kBoltBranch = 28;   // 2⁶ + 1 pontos: deslocamento do ponto médio exato
    Material* matBolt = nullptr; MaterialInstance* miBolt = nullptr; VertexBuffer* boltVb = nullptr; IndexBuffer* boltIb = nullptr;
    utils::Entity bolt{}; bool boltInScene = false;
    // céu: estrelas/planetas (sprites) e Lua (disco com fase real), numa esfera de 550 km (além do corte da névoa)
    static constexpr double kSkyR = 550000.0;
    Material* matStars = nullptr; MaterialInstance* miStars = nullptr; VertexBuffer* starVb = nullptr; IndexBuffer* starIb = nullptr;
    utils::Entity stars{}; bool starsInScene = false; int starCount = 0;
    Material* matMoon = nullptr; MaterialInstance* miMoon = nullptr; VertexBuffer* moonVb = nullptr; IndexBuffer* moonIb = nullptr;
    utils::Entity moon{}; bool moonInScene = false;
    float pixAngle = 0.0017f;
    double vegOriginX = 1e18, vegOriginY = 1e18, grassOriginX = 1e18, grassOriginY = 1e18;
    int treesPlaced = 0; long long leavesPlaced = 0, leavesIndividualPlaced = 0, bladesPlaced = 0;
    // partículas e nuvens
    VertexBuffer* quadVb = nullptr; IndexBuffer* quadIb = nullptr; utils::Entity particles{}; int particleCount = 0;
    VertexBuffer* boxVb = nullptr; IndexBuffer* boxIb = nullptr; utils::Entity clouds{};
    double coverageHour = -1e9; std::uint64_t coverageSig = 0;
    ContinentalStats st;

    Impl(Engine& e, Scene& s, std::string d) : engine(e), scene(s), dir(std::move(d)) {}

    Material* load(const char* name) {
        const auto b = readFile(dir + "/" + name + ".filamat");
        return b.empty() ? nullptr : Material::Builder().package(b.data(), b.size()).build(engine);
    }

    static Texture* rgba8(Engine& e, std::uint32_t res, const std::vector<std::uint8_t>& px, bool srgb) {
        const auto levels = static_cast<std::uint8_t>(std::floor(std::log2(static_cast<double>(res))) + 1);
        Texture* t = Texture::Builder().width(res).height(res).levels(levels).sampler(Texture::Sampler::SAMPLER_2D)
            .format(srgb ? Texture::InternalFormat::SRGB8_A8 : Texture::InternalFormat::RGBA8).usage(Texture::Usage::DEFAULT | Texture::Usage::GEN_MIPMAPPABLE).build(e);
        std::vector<std::uint8_t> copy(px);
        t->setImage(e, 0, ownedPixels(std::move(copy), Texture::Format::RGBA, Texture::Type::UBYTE));
        t->generateMipmaps(e);
        return t;
    }

    /// Ruído 3D Perlin–Worley periódico (64³, R8) para as nuvens.
    Texture* makeNoise3d() {
        constexpr int N = 64;
        std::vector<std::uint8_t> v(static_cast<std::size_t>(N) * N * N);
        auto hash3 = [](int x, int y, int z, int p) {
            x = ((x % p) + p) % p; y = ((y % p) + p) % p; z = ((z % p) + p) % p;
            std::uint32_t h = static_cast<std::uint32_t>(x) * 73856093U ^ static_cast<std::uint32_t>(y) * 19349663U ^ static_cast<std::uint32_t>(z) * 83492791U;
            h = (h ^ (h >> 13)) * 1274126177U; return static_cast<float>((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
        };
        auto worley = [&](float x, float y, float z, int cells) {
            const float fx = x * cells, fy = y * cells, fz = z * cells;
            const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy)), iz = static_cast<int>(std::floor(fz));
            float best = 9;
            for (int k = -1; k <= 1; ++k) for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) {
                const int cx = ix + i, cy = iy + j, cz = iz + k;
                const float px = cx + hash3(cx, cy, cz, cells), py = cy + hash3(cx + 17, cy, cz, cells), pz = cz + hash3(cx, cy + 31, cz, cells);
                const float d = (px - fx) * (px - fx) + (py - fy) * (py - fy) + (pz - fz) * (pz - fz);
                best = std::min(best, d);
            }
            return 1.0f - std::min(1.0f, std::sqrt(best));
        };
        auto vnoise = [&](float x, float y, float z, int p) {
            const float fx = x * p, fy = y * p, fz = z * p;
            const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy)), iz = static_cast<int>(std::floor(fz));
            const float ux = fx - ix, uy = fy - iy, uz = fz - iz;
            const float sx = ux * ux * (3 - 2 * ux), sy = uy * uy * (3 - 2 * uy), sz = uz * uz * (3 - 2 * uz);
            float c[2][2][2];
            for (int k = 0; k < 2; ++k) for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i) c[k][j][i] = hash3(ix + i, iy + j, iz + k, p);
            const float x00 = c[0][0][0] + (c[0][0][1] - c[0][0][0]) * sx, x10 = c[0][1][0] + (c[0][1][1] - c[0][1][0]) * sx;
            const float x01 = c[1][0][0] + (c[1][0][1] - c[1][0][0]) * sx, x11 = c[1][1][0] + (c[1][1][1] - c[1][1][0]) * sx;
            return (x00 + (x10 - x00) * sy) + ((x01 + (x11 - x01) * sy) - (x00 + (x10 - x00) * sy)) * sz;
        };
        for (int z = 0; z < N; ++z) for (int y = 0; y < N; ++y) for (int x = 0; x < N; ++x) {
            const float u = (x + 0.5f) / N, w = (y + 0.5f) / N, s = (z + 0.5f) / N;
            const float perlin = 0.5f * vnoise(u, w, s, 4) + 0.3f * vnoise(u, w, s, 8) + 0.2f * vnoise(u, w, s, 16);
            const float wor = 0.625f * worley(u, w, s, 4) + 0.25f * worley(u, w, s, 8) + 0.125f * worley(u, w, s, 16);
            const float pw = std::clamp(perlin * 0.6f + wor * 0.6f - 0.15f, 0.0f, 1.0f);   // Perlin–Worley (fofo + celular)
            v[(static_cast<std::size_t>(z) * N + y) * N + x] = static_cast<std::uint8_t>(pw * 255.0f);
        }
        Texture* t = Texture::Builder().width(N).height(N).depth(N).levels(1).sampler(Texture::Sampler::SAMPLER_3D).format(Texture::InternalFormat::R8).build(engine);
        t->setImage(engine, 0, 0, 0, 0, N, N, N, ownedPixels(std::move(v), Texture::Format::R, Texture::Type::UBYTE));
        return t;
    }

    void buildIndexBuffers(int res) {
        if (terrIb.count(res)) return;
        const int n = res + 1;
        std::vector<std::uint16_t> idx, widx;
        for (int j = 0; j < res; ++j) for (int i = 0; i < res; ++i) {
            const auto a = static_cast<std::uint16_t>(j * n + i), b = static_cast<std::uint16_t>(a + 1), c = static_cast<std::uint16_t>(a + n), dd = static_cast<std::uint16_t>(c + 1);
            // Filament: X leste, Z sul ⇒ y do mundo cresce para −Z; triângulos com normal para cima
            idx.insert(idx.end(), {a, b, c, b, dd, c});
        }
        widx = idx;
        // saias: 4 bordas, cada vértice de borda duplicado e rebaixado
        const auto base = static_cast<std::uint16_t>(n * n);
        auto edge = [&](int k, int e) -> std::uint16_t {   // e: 0 sul (j=0), 1 norte (j=res), 2 oeste (i=0), 3 leste (i=res)
            if (e == 0) return static_cast<std::uint16_t>(k); if (e == 1) return static_cast<std::uint16_t>(res * n + k);
            if (e == 2) return static_cast<std::uint16_t>(k * n); return static_cast<std::uint16_t>(k * n + res);
        };
        for (int e = 0; e < 4; ++e)
            for (int k = 0; k < res; ++k) {
                const std::uint16_t a = edge(k, e), b = edge(k + 1, e);
                const auto sa = static_cast<std::uint16_t>(base + e * n + k), sb = static_cast<std::uint16_t>(sa + 1);
                idx.insert(idx.end(), {a, sa, b, b, sa, sb, a, b, sa, b, sb, sa});   // dupla face: visível de qualquer lado
            }
        auto mk = [&](std::vector<std::uint16_t>& v) {
            IndexBuffer* ib = IndexBuffer::Builder().indexCount(static_cast<std::uint32_t>(v.size())).bufferType(IndexBuffer::IndexType::USHORT).build(engine);
            const auto cnt = static_cast<std::uint32_t>(v.size());
            ib->setBuffer(engine, owned(std::move(v)));
            return std::make_pair(ib, cnt);
        };
        auto t = mk(idx); terrIb[res] = t.first; terrIbCount[res] = t.second;
        auto w = mk(widx); waterIb[res] = w.first; waterIbCount[res] = w.second;
    }

    // ───────────── thread de trabalho: amostragem dos chunks ─────────────
    static Built build(const japan::JapanWorld& W, const Job& j) {
        Built out; out.key = j.key; out.node = j.node; out.res = j.res;
        const int res = j.res, n = res + 1;
        const double sp = j.node.size / res;
        const double x0 = j.node.cx - j.node.size * 0.5, y0 = j.node.cy - j.node.size * 0.5;
        const double minF = sp * 0.5;
        const LocalSnap* L = j.snap.get();
        const bool useLocal = L && L->valid && sp < 16.0;
        // alturas com borda de 1 célula para as normais
        const int m = n + 2;
        std::vector<double> H(static_cast<std::size_t>(m) * m);
        std::vector<japan::Sample> S(static_cast<std::size_t>(n) * n);
        for (int jj = -1; jj <= n; ++jj) for (int ii = -1; ii <= n; ++ii) {
            const double x = x0 + ii * sp, y = y0 + jj * sp;
            double h;
            if (ii >= 0 && jj >= 0 && ii < n && jj < n) {
                japan::Sample s = W.sample(x, y, minF);
                h = s.elevation;
                S[static_cast<std::size_t>(jj) * n + ii] = s;
            } else h = W.elevation(x, y, minF);
            if (useLocal) h += L->at(L->delta, x, y);
            H[static_cast<std::size_t>(jj + 1) * m + (ii + 1)] = h;
        }
        // offset de UV múltiplo de 512 m: contínuo dentro do nó e em fase entre nós (texturas/ondas periódicas em 512 m)
        const double uvOx = std::floor(x0 / 512.0) * 512.0, uvOy = std::floor(y0 / 512.0) * 512.0;
        std::vector<float3> normals(static_cast<std::size_t>(n) * n + 4 * n);
        out.terr.resize(static_cast<std::size_t>(n) * n + 4 * n);
        out.minY = 1e9f; out.maxY = -1e9f;
        const auto& lakes = W.lakes();
        bool anyWater = false;
        std::vector<double> surf(static_cast<std::size_t>(n) * n, -1e9);
        for (int jj = 0; jj < n; ++jj) for (int ii = 0; ii < n; ++ii) {
            const std::size_t k = static_cast<std::size_t>(jj) * n + ii;
            const double x = x0 + ii * sp, y = y0 + jj * sp;
            const double h = H[static_cast<std::size_t>(jj + 1) * m + (ii + 1)];
            const double hx = H[static_cast<std::size_t>(jj + 1) * m + (ii + 2)] - H[static_cast<std::size_t>(jj + 1) * m + ii];
            const double hy = H[static_cast<std::size_t>(jj + 2) * m + (ii + 1)] - H[static_cast<std::size_t>(jj) * m + (ii + 1)];
            // normal no espaço Filament (X leste, Y cima, Z sul = −norte)
            float3 nn = normalize(float3{static_cast<float>(-hx / (2 * sp)), 1.0f, static_cast<float>(hy / (2 * sp))});
            normals[k] = nn;
            TVtx& v = out.terr[k];
            v.pos = {static_cast<float>(x - j.node.cx), static_cast<float>(h), static_cast<float>(-(y - j.node.cy))};
            v.uv = {static_cast<float>(x - uvOx), static_cast<float>(y - uvOy)};
            const japan::Sample& s = S[k];
            const float slope = std::acos(std::clamp(nn.y, -1.0f, 1.0f)) * 57.29578f;
            v.col[0] = static_cast<std::uint8_t>(static_cast<int>(s.biome) * 255 / 10 + 12);   // bioma/10 (com folga de arredondamento)
            v.col[1] = static_cast<std::uint8_t>(std::clamp(useLocal ? L->at(L->moss, x, y) : (s.biome == japan::Biome::ForestHills ? 0.15f : 0.0f), 0.0f, 1.0f) * 255);
            v.col[2] = static_cast<std::uint8_t>(std::clamp(useLocal ? L->at(L->uv, x, y) : 0.0f, 0.0f, 1.0f) * 255);
            v.col[3] = static_cast<std::uint8_t>(std::clamp(useLocal ? L->at(L->wear, x, y) : 0.0f, 0.0f, 1.0f) * 255);
            const float wet = (s.biome == japan::Biome::Beach || s.biome == japan::Biome::Lake) ? 0.5f : 0.0f;
            v.cust = half4{half(static_cast<float>(h)), half(slope / 90.0f), half(wet), half(0.0f)};
            out.minY = std::min(out.minY, static_cast<float>(h)); out.maxY = std::max(out.maxY, static_cast<float>(h));
            // superfície da água: lago, ou mar (+ maré de tempestade)
            double ws = -1e9;
            for (const auto& Lk : lakes) if (std::hypot(x - Lk.x, y - Lk.y) < Lk.radius * 1.02) { ws = Lk.surface; break; }
            if (ws < -1e8 && h < 3.0) {
                ws = 0.0;
                for (const auto& sg : j.surge) ws = std::max(ws, sg.surge * std::exp(-std::pow(std::hypot(x - sg.x, y - sg.y) / (2.0 * sg.rmax), 2.0)));
            }
            surf[k] = ws;
            if (ws > h + 0.02) anyWater = true;
            // altura acima da linha d'água mais próxima (mar ou lago): faixa de margem molhada/espraiamento no shader
            const double shoreRef = ws > -1e8 ? ws : (h < 12.0 ? 0.0 : -1e9);
            const bool lakeShore = shoreRef > 0.5;   // margem de lago (o mar e a maré de tempestade ficam perto de 0)
            v.cust.w = half(static_cast<float>(shoreRef > -1e8 ? std::clamp(h - shoreRef, -4.0, 16.0) + (lakeShore ? 100.0 : 0.0) : 16.0));
        }
        // saias
        const float skirt = static_cast<float>(sp * 3.0 + 2.0);
        auto edgeIdx = [&](int k, int e) { if (e == 0) return k; if (e == 1) return res * n + k; if (e == 2) return k * n; return k * n + res; };
        for (int e = 0; e < 4; ++e) for (int k = 0; k < n; ++k) {
            const std::size_t src = static_cast<std::size_t>(edgeIdx(k, e)), dst = static_cast<std::size_t>(n) * n + static_cast<std::size_t>(e * n + k);
            out.terr[dst] = out.terr[src];
            out.terr[dst].pos.y -= skirt;
            normals[dst] = normals[src];
        }
        out.minY -= skirt;
        {
            std::vector<short4> q(out.terr.size());
            auto* so = geometry::SurfaceOrientation::Builder().vertexCount(normals.size()).normals(normals.data()).build();
            so->getQuats(q.data(), q.size());
            delete so;
            for (std::size_t k = 0; k < q.size(); ++k) out.terr[k].tan = q[k];
        }
        if (anyWater) {
            out.hasWater = true;
            out.water.resize(static_cast<std::size_t>(n) * n);
            std::vector<float3> wn(out.water.size(), float3{0, 1, 0});
            std::vector<short4> q(out.water.size());
            auto* so = geometry::SurfaceOrientation::Builder().vertexCount(wn.size()).normals(wn.data()).build();
            so->getQuats(q.data(), q.size()); delete so;
            for (int jj = 0; jj < n; ++jj) for (int ii = 0; ii < n; ++ii) {
                const std::size_t k = static_cast<std::size_t>(jj) * n + ii;
                const double h = H[static_cast<std::size_t>(jj + 1) * m + (ii + 1)];
                const double ws = surf[k] > -1e8 ? surf[k] : h - 1.0;
                const double depth = std::max(0.0, ws - h);
                WVtx& w = out.water[k];
                w.pos = {out.terr[k].pos.x, static_cast<float>(depth > 0 ? ws : h - 0.5), out.terr[k].pos.z};
                w.tan = q[k]; w.uv = out.terr[k].uv;
                const bool seaV = ws < 0.5 && depth > 0;
                if (seaV) out.sea = true;
                w.cust = half4{half(static_cast<float>(std::min(depth, 60000.0))), half(static_cast<float>(ws)), half(seaV ? 1.0f : 0.0f), half(0.0f)};
                out.maxY = std::max(out.maxY, static_cast<float>(ws) + 8.0f);
            }
            const std::size_t c = static_cast<std::size_t>(n / 2) * n + static_cast<std::size_t>(n / 2);
            out.centerDepth = std::max(0.0, surf[c] - H[static_cast<std::size_t>(n / 2 + 1) * m + (n / 2 + 1)]);
        }
        return out;
    }

    void workerLoop() {
        for (;;) {
            Job j;
            {
                std::unique_lock lk(mu);
                cv.wait(lk, [&] { return quit || !jobs.empty(); });
                if (quit) return;
                j = std::move(jobs.front()); jobs.pop_front();
                ++busy;
            }
            Built b = build(*world, j);
            {
                std::lock_guard lk(mu);
                done.push_back(std::move(b));
                --busy;
            }
        }
    }

    void upload(Built&& b) {
        Chunk c; c.key = b.key; c.node = b.node; c.res = b.res; c.minY = b.minY; c.maxY = b.maxY; c.sea = b.sea;
        buildIndexBuffers(b.res);
        auto& rm = engine.getRenderableManager();
        auto& tm = engine.getTransformManager();
        const auto nverts = static_cast<std::uint32_t>(b.terr.size());
        c.vb = VertexBuffer::Builder().vertexCount(nverts).bufferCount(1)
            .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, offsetof(TVtx, pos), sizeof(TVtx))
            .attribute(VertexAttribute::TANGENTS, 0, VertexBuffer::AttributeType::SHORT4, offsetof(TVtx, tan), sizeof(TVtx)).normalized(VertexAttribute::TANGENTS)
            .attribute(VertexAttribute::UV0, 0, VertexBuffer::AttributeType::FLOAT2, offsetof(TVtx, uv), sizeof(TVtx))
            .attribute(VertexAttribute::COLOR, 0, VertexBuffer::AttributeType::UBYTE4, offsetof(TVtx, col), sizeof(TVtx)).normalized(VertexAttribute::COLOR)
            .attribute(VertexAttribute::CUSTOM0, 0, VertexBuffer::AttributeType::HALF4, offsetof(TVtx, cust), sizeof(TVtx))
            .build(engine);
        c.vb->setBufferAt(engine, 0, owned(std::move(b.terr)));
        c.e = utils::EntityManager::get().create();
        const float hs = static_cast<float>(b.node.size * 0.5);
        Box box; box.set(float3{-hs, c.minY, -hs}, float3{hs, c.maxY, hs});
        const bool fine = b.node.size < 4000.0;
        RenderableManager::Builder(1).boundingBox(box).geometry(0, RenderableManager::PrimitiveType::TRIANGLES, c.vb, terrIb[b.res], 0, terrIbCount[b.res])
            .material(0, miTerrain).castShadows(fine).receiveShadows(true).culling(true).build(engine, c.e);
        tm.create(c.e);
        if (b.hasWater && miWater) {
            c.wvb = VertexBuffer::Builder().vertexCount(static_cast<std::uint32_t>(b.water.size())).bufferCount(1)
                .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, offsetof(WVtx, pos), sizeof(WVtx))
                .attribute(VertexAttribute::TANGENTS, 0, VertexBuffer::AttributeType::SHORT4, offsetof(WVtx, tan), sizeof(WVtx)).normalized(VertexAttribute::TANGENTS)
                .attribute(VertexAttribute::UV0, 0, VertexBuffer::AttributeType::FLOAT2, offsetof(WVtx, uv), sizeof(WVtx))
                .attribute(VertexAttribute::CUSTOM0, 0, VertexBuffer::AttributeType::HALF4, offsetof(WVtx, cust), sizeof(WVtx))
                .build(engine);
            c.wvb->setBufferAt(engine, 0, owned(std::move(b.water)));
            c.we = utils::EntityManager::get().create();
            Box wb; wb.set(float3{-hs, c.minY, -hs}, float3{hs, c.maxY, hs});
            RenderableManager::Builder(1).boundingBox(wb).geometry(0, RenderableManager::PrimitiveType::TRIANGLES, c.wvb, waterIb[b.res], 0, waterIbCount[b.res])
                .material(0, miWater).castShadows(false).receiveShadows(true).culling(true).build(engine, c.we);
            tm.create(c.we);
        }
        (void)rm;
        chunks[c.key] = c;
        if (b.centerDepth >= 0) st.nearestWaterDepth = b.centerDepth;
    }

    void destroyChunk(Chunk& c) {
        auto& em = utils::EntityManager::get();
        if (c.inScene) { scene.remove(c.e); if (!c.we.isNull()) scene.remove(c.we); }
        engine.destroy(c.e); em.destroy(c.e);
        if (!c.we.isNull()) { engine.destroy(c.we); em.destroy(c.we); }
        if (c.vb) engine.destroy(c.vb);
        if (c.wvb) engine.destroy(c.wvb);
    }

    // ───────────── vegetação instanciada ─────────────
    template <class V> static VertexBuffer* meshVb(Engine& e, const std::vector<V>& verts, bool leaf) {
        struct GV { float3 pos{}; short4 tan{}; float2 uv{}; std::uint8_t col[4]{}; half4 cust = half4(half(0.0f)); };
        std::vector<float3> nrm(verts.size());
        for (std::size_t i = 0; i < verts.size(); ++i) nrm[i] = normalize(float3{verts[i].normal.x, verts[i].normal.y, verts[i].normal.z});
        std::vector<short4> q(verts.size());
        auto* so = geometry::SurfaceOrientation::Builder().vertexCount(nrm.size()).normals(nrm.data()).build();
        so->getQuats(q.data(), q.size()); delete so;
        std::vector<GV> g(verts.size());
        for (std::size_t i = 0; i < verts.size(); ++i) {
            const auto& v = verts[i];
            g[i].pos = {v.pos.x, v.pos.y, v.pos.z}; g[i].tan = q[i]; g[i].uv = {v.u, v.v};
            g[i].col[0] = static_cast<std::uint8_t>(std::clamp(v.r, 0.0f, 1.0f) * 255); g[i].col[1] = static_cast<std::uint8_t>(std::clamp(v.g, 0.0f, 1.0f) * 255);
            g[i].col[2] = static_cast<std::uint8_t>(std::clamp(v.b, 0.0f, 1.0f) * 255); g[i].col[3] = static_cast<std::uint8_t>(std::clamp(v.sway, 0.0f, 1.0f) * 255);
            g[i].cust = half4{half(0.0f), half(0.0f), half(0.0f), half(0.0f)};
        }
        auto b = VertexBuffer::Builder().vertexCount(static_cast<std::uint32_t>(g.size())).bufferCount(1)
            .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, offsetof(GV, pos), sizeof(GV))
            .attribute(VertexAttribute::TANGENTS, 0, VertexBuffer::AttributeType::SHORT4, offsetof(GV, tan), sizeof(GV)).normalized(VertexAttribute::TANGENTS)
            .attribute(VertexAttribute::UV0, 0, VertexBuffer::AttributeType::FLOAT2, offsetof(GV, uv), sizeof(GV))
            .attribute(VertexAttribute::COLOR, 0, VertexBuffer::AttributeType::UBYTE4, offsetof(GV, col), sizeof(GV)).normalized(VertexAttribute::COLOR);
        if (!leaf) b.attribute(VertexAttribute::CUSTOM0, 0, VertexBuffer::AttributeType::HALF4, offsetof(GV, cust), sizeof(GV));
        VertexBuffer* vb = b.build(e);
        vb->setBufferAt(e, 0, owned(std::move(g)));
        return vb;
    }
    IndexBuffer* meshIb(const std::vector<std::uint32_t>& idx) {
        IndexBuffer* ib = IndexBuffer::Builder().indexCount(static_cast<std::uint32_t>(idx.size())).bufferType(IndexBuffer::IndexType::UINT).build(engine);
        std::vector<std::uint32_t> c(idx);
        ib->setBuffer(engine, owned(std::move(c)));
        return ib;
    }
    void initSet(InstancedSet& s, VertexBuffer* vb, IndexBuffer* ib, std::uint32_t icount, Material* mat, int capacity, bool leaves, float shape) {
        s.vb = vb; s.ib = ib; s.indexCount = icount; s.isLeaves = leaves; s.capacity = std::max(1, capacity);
        s.mi = mat->createInstance();
        const int texels = s.capacity * 2, rows = (texels + 1023) / 1024;
        s.data = Texture::Builder().width(1024).height(static_cast<std::uint32_t>(rows)).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
            .format(Texture::InternalFormat::RGBA32F).build(engine);
        TextureSampler nearest(TextureSampler::MinFilter::NEAREST, TextureSampler::MagFilter::NEAREST);
        s.mi->setParameter("instData", s.data, nearest);
        if (leaves) s.mi->setParameter("shape", shape);
        else {
            TextureSampler smp(TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR, TextureSampler::MagFilter::LINEAR, TextureSampler::WrapMode::REPEAT);
            s.mi->setParameter("rockAlbedo", rockA, smp); s.mi->setParameter("rockDetail", rockD, smp);
            s.mi->setParameter("barkAlbedo", barkA, smp); s.mi->setParameter("barkDetail", barkD, smp);
            s.mi->setParameter("mode", 1.0f); s.mi->setParameter("snowLine", 1e9f); s.mi->setParameter("wetness", 0.0f);
        }
    }
    void fillSet(InstancedSet& s, const std::vector<float4>& texels, int count, const Box& box) {
        auto& em = utils::EntityManager::get();
        if (!s.e.isNull()) { scene.remove(s.e); engine.destroy(s.e); em.destroy(s.e); s.e = {}; }
        s.count = std::min(count, s.capacity);
        if (s.count <= 0) return;
        const int rows = static_cast<int>(s.data->getHeight());
        std::vector<float4> img(static_cast<std::size_t>(rows) * 1024, float4{0});
        std::copy(texels.begin(), texels.begin() + std::min<std::size_t>(texels.size(), img.size()), img.begin());
        s.data->setImage(engine, 0, ownedPixels(std::move(img), Texture::Format::RGBA, Texture::Type::FLOAT));
        s.e = em.create();
        RenderableManager::Builder(1).boundingBox(box).geometry(0, RenderableManager::PrimitiveType::TRIANGLES, s.vb, s.ib, 0, s.indexCount)
            .material(0, s.mi).instances(static_cast<std::size_t>(s.count)).castShadows(!s.isLeaves || s.perInstanceLeaves > 50).receiveShadows(true).culling(false).build(engine, s.e);
        engine.getTransformManager().create(s.e);
        scene.addEntity(s.e);
    }

    void placeVegetation(const ContinentalView& v) {
        const ContinentalTier& T = v.tier;
        vegOriginX = std::floor(v.camX / 64.0) * 64.0; vegOriginY = std::floor(v.camY / 64.0) * 64.0;
        const double R = T.treeFar, spacing = 9.0;
        std::vector<float4> tex[3][2]; int cnt[3][2] = {};
        long long leaves = 0, leavesIndividual = 0; const long long leafBudget = static_cast<long long>(T.instanceBudget * 0.6);
        const int N = static_cast<int>(R / spacing);
        // ordem por distância (mais perto primeiro: o orçamento corta os mais longe)
        std::vector<std::pair<double, std::pair<int, int>>> cells;
        for (int j = -N; j <= N; ++j) for (int i = -N; i <= N; ++i) { const double d = std::hypot(i, j) * spacing; if (d <= R) cells.push_back({d, {i, j}}); }
        std::sort(cells.begin(), cells.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        const auto gx0 = static_cast<std::int64_t>(std::floor(v.camX / spacing)), gy0 = static_cast<std::int64_t>(std::floor(v.camY / spacing));
        int trees = 0;
        for (const auto& c : cells) {
            const std::int64_t gi = gx0 + c.second.first, gj = gy0 + c.second.second;
            std::uint64_t h = static_cast<std::uint64_t>(gi) * 0x9E3779B97F4A7C15ULL ^ static_cast<std::uint64_t>(gj) * 0xC2B2AE3D27D4EB4FULL;
            h ^= h >> 31; h *= 0xBF58476D1CE4E5B9ULL; h ^= h >> 29;
            const double rx = (h & 0xFFFF) / 65535.0, ry = ((h >> 16) & 0xFFFF) / 65535.0, rk = ((h >> 32) & 0xFFFF) / 65535.0;
            const double x = (gi + rx) * spacing, y = (gj + ry) * spacing;
            const japan::Sample s = v.world->sample(x, y, 4.0);
            double dens = 0;
            switch (s.biome) {
                case japan::Biome::ForestHills: dens = 0.78; break;
                case japan::Biome::Alpine: dens = s.elevation < 2600 ? 0.55 : 0.0; break;
                case japan::Biome::CorridorPlain: dens = 0.16; break;
                case japan::Biome::Volcanic: dens = s.elevation < 2100 ? 0.18 : 0.0; break;
                default: dens = 0;
            }
            if (dens <= 0 || rk > dens) continue;
            if (v.world->slopeDeg(x, y, 6.0) > 35.0) continue;
            if (std::hypot(x - v.camX, y - v.camY) < 6.0) continue;   // clareira: nenhum tronco atravessa a câmera
            bool shore = false;   // praia e barranco baixo dos lagos ficam sem árvores (a água sobe e desce ali)
            for (const auto& Lk : v.world->lakes()) if (std::hypot(x - Lk.x, y - Lk.y) < Lk.radius * 1.3 && s.elevation - Lk.surface < 4.0) { shore = true; break; }
            if (shore) continue;
            const int sp = s.elevation > 1700 ? 0 : s.elevation > 900 ? (rk < dens * 0.6 ? 1 : 0) : (rk < dens * 0.7 ? 2 : 1);
            const int lod = c.first < T.treeNear ? 0 : 1;
            // orçamento em instâncias (raminhos) — cada raminho desenha 7 folhas ou 24 acículas
            const std::uint32_t perTree = models[sp][lod].leafCount();
            if (leaves + perTree > leafBudget) { if (lod == 0) continue; else break; }
            leavesIndividual += models[sp][lod].individualLeaves();
            const double ground = s.elevation + (v.local ? v.local->deltaAt(x, y) : 0.0);
            const float scale = static_cast<float>(0.75 + 0.5 * ((h >> 48) & 0xFF) / 255.0);
            const float th = static_cast<float>(((h >> 40) & 0xFF) / 255.0 * 6.2831853);
            const bot::WindLoad wl = bot::windOnTrunk(10.0, models[sp][lod].height * scale, models[sp][lod].trunkRadius * scale, 0.6 * models[sp][lod].crownRadius * models[sp][lod].height * scale * scale);
            const float stiff = static_cast<float>(std::clamp(wl.bendAngleRad * 25.0, 0.2, 2.5));
            tex[sp][lod].push_back(float4{static_cast<float>(x - vegOriginX), static_cast<float>(ground) - 0.15f, static_cast<float>(-(y - vegOriginY)), scale});
            tex[sp][lod].push_back(float4{std::cos(th), std::sin(th), stiff, 1.0f});
            ++cnt[sp][lod]; leaves += perTree; ++trees;
        }
        const float Rf = static_cast<float>(R + 64);
        Box box; box.set(float3{-Rf, -100.0f, -Rf}, float3{Rf, 4200.0f, Rf});
        for (int sp = 0; sp < 3; ++sp) for (int lod = 0; lod < 2; ++lod) {
            fillSet(treeBark[sp][lod], tex[sp][lod], cnt[sp][lod], box);
            fillSet(treeLeaves[sp][lod], tex[sp][lod], cnt[sp][lod], box);
        }
        treesPlaced = trees; leavesPlaced = leaves; leavesIndividualPlaced = leavesIndividual;
        placeRocks(v);
    }

    // matacões: margens (praias, lagos, linha d'água), tálus no pé dos paredões e campos de lava
    void placeRocks(const ContinentalView& v) {
        const ContinentalTier& T = v.tier;
        const double R = std::min(static_cast<double>(T.treeFar), 420.0), spacing = 5.0, nearR = 90.0;
        std::vector<float4> tex[2][2]; int cnt[2][2] = {};
        const int N = static_cast<int>(R / spacing);
        const auto gx0 = static_cast<std::int64_t>(std::floor(v.camX / spacing)), gy0 = static_cast<std::int64_t>(std::floor(v.camY / spacing));
        int placed = 0;
        for (int j = -N; j <= N; ++j) for (int i = -N; i <= N; ++i) {
            const double dc = std::hypot(i, j) * spacing;
            if (dc > R) continue;
            const std::int64_t gi = gx0 + i, gj = gy0 + j;
            std::uint64_t h = static_cast<std::uint64_t>(gi) * 0xA24BAED4963EE407ULL ^ static_cast<std::uint64_t>(gj) * 0x9FB21C651E98DF25ULL;
            h ^= h >> 31; h *= 0xBF58476D1CE4E5B9ULL; h ^= h >> 29;
            const double rk = (h & 0xFFFF) / 65535.0;
            if (rk > 0.4) continue;   // nenhuma regra passa de 0,35
            const double x = (gi + ((h >> 16) & 0xFF) / 255.0) * spacing, y = (gj + ((h >> 24) & 0xFF) / 255.0) * spacing;
            const japan::Sample s = v.world->sample(x, y, 2.0);
            const double slope = v.world->slopeDeg(x, y, 4.0);
            double dens = 0, smin = 0.4, smax = 1.4, hue = 0.25;
            double ws = 0.0;
            for (const auto& Lk : v.world->lakes()) if (std::hypot(x - Lk.x, y - Lk.y) < Lk.radius * 1.15) { ws = Lk.surface; hue = Lk.volcanic ? 0.85 : 0.3; break; }
            const double above = s.elevation - ws;
            if (above > -1.2 && above < 3.0 && slope < 30.0 && s.biome != japan::Biome::DeepOcean) { dens = s.biome == japan::Biome::Beach ? 0.20 : 0.32; smin = 0.3; smax = 1.3; }   // margem
            else if (slope > 26.0 && slope < 42.0 && (s.biome == japan::Biome::Alpine || s.biome == japan::Biome::Volcanic || s.biome == japan::Biome::ForestHills)) { dens = 0.22; smin = 0.5; smax = 2.4; hue = 0.45; }   // tálus
            else if (s.biome == japan::Biome::Volcanic && slope < 26.0) { dens = 0.10; smin = 0.4; smax = 1.8; hue = 0.9; }   // lava em blocos
            else if (s.biome == japan::Biome::Alpine && s.elevation > 2400) { dens = 0.12; smin = 0.4; smax = 1.6; hue = 0.35; }
            if (s.biome == japan::Biome::Volcanic) hue = 0.9;
            if (dens <= 0 || rk > dens) continue;
            const int lod = dc < nearR ? 0 : 1, shape = static_cast<int>((h >> 33) & 1);
            if (cnt[shape][lod] >= rocks[shape][lod].capacity) continue;
            const double u = ((h >> 40) & 0xFF) / 255.0;
            const float scale = static_cast<float>(smin + (smax - smin) * u * u);           // muitos pequenos, poucos grandes
            const double ground = s.elevation + (v.local ? v.local->deltaAt(x, y) : 0.0);
            const float th = static_cast<float>(((h >> 48) & 0xFF) / 255.0 * 6.2831853);
            tex[shape][lod].push_back(float4{static_cast<float>(x - vegOriginX), static_cast<float>(ground) - 0.18f * scale, static_cast<float>(-(y - vegOriginY)), scale});
            tex[shape][lod].push_back(float4{std::cos(th), std::sin(th), 0.0f, static_cast<float>(std::clamp(hue + 0.15 * (u - 0.5), 0.0, 1.0))});
            ++cnt[shape][lod]; ++placed;
        }
        const float Rf = static_cast<float>(R + 64);
        Box box; box.set(float3{-Rf, -100.0f, -Rf}, float3{Rf, 4200.0f, Rf});
        for (int sh = 0; sh < 2; ++sh) for (int lod = 0; lod < 2; ++lod) fillSet(rocks[sh][lod], tex[sh][lod], cnt[sh][lod], box);
        rocksPlaced = placed;
    }

    void placeGrass(const ContinentalView& v) {
        const ContinentalTier& T = v.tier;
        grassOriginX = std::floor(v.camX / 16.0) * 16.0; grassOriginY = std::floor(v.camY / 16.0) * 16.0;
        const double R = T.grassRadius, step = 2.0;
        const long long budget = std::max<long long>(0, T.instanceBudget - leavesPlaced);
        const int maxPatches = static_cast<int>(std::min<long long>(grass.capacity, budget / std::max(1, T.bladesPerPatch)));
        std::vector<float4> tex; int n = 0;
        const int N = static_cast<int>(R / step);
        std::vector<std::pair<double, std::pair<int, int>>> cells;
        for (int j = -N; j <= N; ++j) for (int i = -N; i <= N; ++i) { const double d = std::hypot(i, j) * step; if (d <= R) cells.push_back({d, {i, j}}); }
        std::sort(cells.begin(), cells.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        const auto gx0 = static_cast<std::int64_t>(std::floor(v.camX / step)), gy0 = static_cast<std::int64_t>(std::floor(v.camY / step));
        for (const auto& c : cells) {
            if (n >= maxPatches) break;
            const std::int64_t gi = gx0 + c.second.first, gj = gy0 + c.second.second;
            std::uint64_t h = static_cast<std::uint64_t>(gi) * 0xD6E8FEB86659FD93ULL ^ static_cast<std::uint64_t>(gj) * 0x9E3779B97F4A7C15ULL;
            h ^= h >> 32; h *= 0xBF58476D1CE4E5B9ULL; h ^= h >> 29;
            const double keep = std::min(1.0, std::pow(18.0 / std::max(c.first, 1.0), 1.4));   // densidade cai com a distância
            if ((h & 0xFFFF) / 65535.0 > keep) continue;
            const double x = (gi + ((h >> 16) & 0xFF) / 255.0) * step, y = (gj + ((h >> 24) & 0xFF) / 255.0) * step;
            const japan::Sample s = v.world->sample(x, y, 2.0);
            const bool grassy = s.biome == japan::Biome::CorridorPlain || s.biome == japan::Biome::ForestHills || (s.biome == japan::Biome::Alpine && s.elevation < 1900);
            if (!grassy || s.elevation < 1.0) continue;
            bool beach = false;   // praia de cascalho dos lagos: sem grama até ~1,8 m acima da água
            for (const auto& Lk : v.world->lakes()) if (std::hypot(x - Lk.x, y - Lk.y) < Lk.radius * 1.1 && s.elevation - Lk.surface < 1.8) { beach = true; break; }
            if (beach) continue;
            const double ground = s.elevation + (v.local ? v.local->deltaAt(x, y) : 0.0);
            const float scale = static_cast<float>((0.8 + 0.4 * ((h >> 40) & 0xFF) / 255.0) * (1.0 + c.first / R));   // tufos mais largos ao longe
            const float th = static_cast<float>(((h >> 48) & 0xFF) / 255.0 * 6.2831853);
            tex.push_back(float4{static_cast<float>(x - grassOriginX), static_cast<float>(ground), static_cast<float>(-(y - grassOriginY)), scale});
            tex.push_back(float4{std::cos(th), std::sin(th), 1.0f, 1.0f});
            ++n;
        }
        const float Rf = static_cast<float>(R + 16);
        Box box; box.set(float3{-Rf, -100.0f, -Rf}, float3{Rf, 4200.0f, Rf});
        fillSet(grass, tex, n, box);
        bladesPlaced = static_cast<long long>(n) * T.bladesPerPatch;
    }

    void updateCoverage(const ContinentalView& v) {
        if (!v.weather) return;
        std::uint64_t sig = v.weather->active().size();
        for (const auto& e : v.weather->active()) sig = sig * 1315423911ULL + e.id;
        if (std::fabs(v.weather->hours() - coverageHour) < 0.5 && sig == coverageSig) return;
        coverageHour = v.weather->hours(); coverageSig = sig;
        constexpr int G = 128;
        std::vector<std::uint8_t> px(static_cast<std::size_t>(G) * G);
        for (int j = 0; j < G; ++j) for (int i = 0; i < G; ++i)
            px[static_cast<std::size_t>(j) * G + i] = static_cast<std::uint8_t>(std::clamp(v.weather->cloudAt((i + 0.5) * japan::kDomainM / G, (j + 0.5) * japan::kDomainM / G), 0.0, 1.0) * 255);
        coverage->setImage(engine, 0, ownedPixels(std::move(px), Texture::Format::R, Texture::Type::UBYTE));
    }
};

ContinentalScene::ContinentalScene(Engine& engine, Scene& scene, const std::string& materialDir) : d_(std::make_unique<Impl>(engine, scene, materialDir)) {
    Impl& d = *d_;
    d.matTerrain = d.load("girassol_ultra_pbr_pom"); d.matLeaves = d.load("girassol_leaves"); d.matWater = d.load("girassol_ocean_lake");
    d.matParticles = d.load("girassol_particles"); d.matClouds = d.load("girassol_volumetric_cloud_tornado");
    d.matBolt = d.load("girassol_lightning");
    d.matStars = d.load("girassol_stars"); d.matMoon = d.load("girassol_moon");
    if (!d.matTerrain || !d.matLeaves) return;
    const ProcTexture rock = synthesizeSurface(ProcSurface::Rock, 512), bark = synthesizeSurface(ProcSurface::Bark, 256);
    d.rockA = Impl::rgba8(engine, rock.res, rock.albedo, true); d.rockD = Impl::rgba8(engine, rock.res, rock.detail, false);
    d.barkA = Impl::rgba8(engine, bark.res, bark.albedo, true); d.barkD = Impl::rgba8(engine, bark.res, bark.detail, false);
    TextureSampler smp(TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR, TextureSampler::MagFilter::LINEAR, TextureSampler::WrapMode::REPEAT);
    smp.setAnisotropy(8.0f);
    d.miTerrain = d.matTerrain->createInstance();
    d.miTerrain->setParameter("rockAlbedo", d.rockA, smp); d.miTerrain->setParameter("rockDetail", d.rockD, smp);
    d.miTerrain->setParameter("barkAlbedo", d.barkA, smp); d.miTerrain->setParameter("barkDetail", d.barkD, smp);
    d.miTerrain->setParameter("mode", 0.0f); d.miTerrain->setParameter("wetness", 0.0f); d.miTerrain->setParameter("snowLine", 3400.0f);
    {   // o terreno não usa instâncias, mas o parâmetro precisa de uma textura válida
        d.dummyInst = Texture::Builder().width(1).height(1).levels(1).sampler(Texture::Sampler::SAMPLER_2D).format(Texture::InternalFormat::RGBA32F).build(engine);
        std::vector<float4> one{float4{0}};
        d.dummyInst->setImage(engine, 0, ownedPixels(std::move(one), Texture::Format::RGBA, Texture::Type::FLOAT));
        d.miTerrain->setParameter("instData", d.dummyInst, TextureSampler(TextureSampler::MinFilter::NEAREST, TextureSampler::MagFilter::NEAREST));
    }
    if (d.matWater) d.miWater = d.matWater->createInstance();
    // árvores: 3 espécies × 2 LOD
    const bot::Species species[3] = {bot::Species::AlpinePine, bot::Species::Cedar, bot::Species::Broadleaf};
    for (int s = 0; s < 3; ++s) for (int lod = 0; lod < 2; ++lod) {
        bot::TreeParams p; p.species = species[s]; p.height = s == 2 ? 15.0f : 21.0f; p.seed = static_cast<std::uint32_t>(11 + s);
        if (lod == 1) { p.maxDepth = 3; p.leavesPerTwig = 6; p.leafScale = 2.0f; p.radialSegments = 5; }
        d.models[s][lod] = bot::generateTree(p);
        const auto& m = d.models[s][lod];
        const int cap = lod == 0 ? 600 : 4000;
        d.initSet(d.treeBark[s][lod], Impl::meshVb(engine, m.bark, false), d.meshIb(m.barkIndices), static_cast<std::uint32_t>(m.barkIndices.size()), d.matTerrain, cap, false, 0);
        d.initSet(d.treeLeaves[s][lod], Impl::meshVb(engine, m.leaves, true), d.meshIb(m.leafIndices), static_cast<std::uint32_t>(m.leafIndices.size()), d.matLeaves, cap, true, s == 2 ? 0.0f : 1.0f);
        d.treeLeaves[s][lod].perInstanceLeaves = m.leafCount();
    }
    const bot::GrassPatch g = bot::generateGrassPatch(420, 2.0f, 5);
    d.initSet(d.grass, Impl::meshVb(engine, g.vertices, true), d.meshIb(g.indices), static_cast<std::uint32_t>(g.indices.size()), d.matLeaves, 8000, true, 2.0f);
    d.grass.perInstanceLeaves = g.blades;
    // matacões facetados (mesmo material PBR/POM em modo 2: triplanar, musgo no topo, molhados sob chuva)
    for (int shape = 0; shape < 2; ++shape) for (int lod = 0; lod < 2; ++lod) {
        d.rockModels[shape][lod] = bot::generateBoulder(static_cast<std::uint32_t>(31 + shape * 7), lod == 0 ? 2 : 1, 7);
        const auto& m = d.rockModels[shape][lod];
        d.initSet(d.rocks[shape][lod], Impl::meshVb(engine, m.vertices, false), d.meshIb(m.indices), static_cast<std::uint32_t>(m.indices.size()), d.matTerrain, lod == 0 ? 1200 : 2400, false, 0);
        d.rocks[shape][lod].mi->setParameter("mode", 2.0f);
    }
    if (d.matMoon) {   // quadrado unitário (−1..1) com UV 0..1; orientação e tamanho por quadro
        d.miMoon = d.matMoon->createInstance();
        struct MV { float3 p; float2 uv; };
        std::vector<MV> mv{{{-1, -1, 0}, {0, 0}}, {{1, -1, 0}, {1, 0}}, {{-1, 1, 0}, {0, 1}}, {{1, 1, 0}, {1, 1}}};
        d.moonVb = VertexBuffer::Builder().vertexCount(4).bufferCount(1)
            .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, 0, sizeof(MV))
            .attribute(VertexAttribute::UV0, 0, VertexBuffer::AttributeType::FLOAT2, 12, sizeof(MV)).build(engine);
        d.moonVb->setBufferAt(engine, 0, owned(std::move(mv)));
        std::vector<std::uint16_t> mi{0, 1, 2, 2, 1, 3};
        d.moonIb = IndexBuffer::Builder().indexCount(6).bufferType(IndexBuffer::IndexType::USHORT).build(engine);
        d.moonIb->setBuffer(engine, owned(std::move(mi)));
        d.moon = utils::EntityManager::get().create();
        Box big; big.set(float3{-1.0f}, float3{1.0f});
        RenderableManager::Builder(1).boundingBox(big).geometry(0, RenderableManager::PrimitiveType::TRIANGLES, d.moonVb, d.moonIb, 0, 6)
            .material(0, d.miMoon).castShadows(false).receiveShadows(false).culling(false).priority(5).build(engine, d.moon);
        engine.getTransformManager().create(d.moon);
    }
    if (d.matStars) d.miStars = d.matStars->createInstance();
    if (d.matBolt) {
        d.miBolt = d.matBolt->createInstance();
        constexpr int nPts = Impl::kBoltMain + Impl::kBoltBranch, nV = nPts * 3;
        d.boltVb = VertexBuffer::Builder().vertexCount(nV).bufferCount(1)
            .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, 0, 16)
            .attribute(VertexAttribute::COLOR, 0, VertexBuffer::AttributeType::UBYTE4, 12, 16).normalized(VertexAttribute::COLOR).build(engine);
        std::vector<std::uint16_t> idx;
        auto strip = [&](int first, int count) {   // 4 triângulos por segmento (borda-eixo-borda)
            for (int k = 0; k + 1 < count; ++k) {
                const auto a = static_cast<std::uint16_t>((first + k) * 3), b = static_cast<std::uint16_t>((first + k + 1) * 3);
                for (int side = 0; side < 2; ++side) {
                    const auto o = static_cast<std::uint16_t>(side), c = static_cast<std::uint16_t>(side + 1);
                    idx.insert(idx.end(), {static_cast<std::uint16_t>(a + o), static_cast<std::uint16_t>(b + o), static_cast<std::uint16_t>(a + c),
                                           static_cast<std::uint16_t>(a + c), static_cast<std::uint16_t>(b + o), static_cast<std::uint16_t>(b + c)});
                }
            }
        };
        strip(0, Impl::kBoltMain); strip(Impl::kBoltMain, Impl::kBoltBranch);
        d.boltIb = IndexBuffer::Builder().indexCount(static_cast<std::uint32_t>(idx.size())).bufferType(IndexBuffer::IndexType::USHORT).build(engine);
        const auto icount = static_cast<std::uint32_t>(idx.size());
        d.boltIb->setBuffer(engine, owned(std::move(idx)));
        d.bolt = utils::EntityManager::get().create();
        Box big; big.set(float3{-2e5f}, float3{2e5f});
        RenderableManager::Builder(1).boundingBox(big).geometry(0, RenderableManager::PrimitiveType::TRIANGLES, d.boltVb, d.boltIb, 0, icount)
            .material(0, d.miBolt).castShadows(false).receiveShadows(false).culling(false).priority(5).build(engine, d.bolt);
    }
    {
        d.flashLight = utils::EntityManager::get().create();
        // luz PONTUAL na nuvem (o Filament só admite uma luz direcional: a do sol)
        LightManager::Builder(LightManager::Type::POINT).color(float3{0.80f, 0.85f, 1.0f}).intensityCandela(0.0f)
            .position(float3{0, 4000, 0}).falloff(60000.0f).castShadows(false).build(engine, d.flashLight);
        scene.addEntity(d.flashLight);
    }
    // quad compartilhado (partículas) e caixa das nuvens
    {
        struct QV { float3 p; float2 uv; };
        std::vector<QV> q{{{0, 0, 0}, {0, 0}}, {{1, 0, 0}, {1, 0}}, {{0, 1, 0}, {0, 1}}, {{1, 1, 0}, {1, 1}}};
        d.quadVb = VertexBuffer::Builder().vertexCount(4).bufferCount(1)
            .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, 0, sizeof(QV))
            .attribute(VertexAttribute::UV0, 0, VertexBuffer::AttributeType::FLOAT2, 12, sizeof(QV)).build(engine);
        d.quadVb->setBufferAt(engine, 0, owned(std::move(q)));
        std::vector<std::uint16_t> qi{0, 1, 2, 2, 1, 3};
        d.quadIb = IndexBuffer::Builder().indexCount(6).bufferType(IndexBuffer::IndexType::USHORT).build(engine);
        d.quadIb->setBuffer(engine, owned(std::move(qi)));
        std::vector<float3> bv{{-1, -1, -1}, {1, -1, -1}, {-1, 1, -1}, {1, 1, -1}, {-1, -1, 1}, {1, -1, 1}, {-1, 1, 1}, {1, 1, 1}};
        d.boxVb = VertexBuffer::Builder().vertexCount(8).bufferCount(1).attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, 0, 12).build(engine);
        d.boxVb->setBufferAt(engine, 0, owned(std::move(bv)));
        std::vector<std::uint16_t> bi{0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5};
        d.boxIb = IndexBuffer::Builder().indexCount(36).bufferType(IndexBuffer::IndexType::USHORT).build(engine);
        d.boxIb->setBuffer(engine, owned(std::move(bi)));
    }
    if (d.matParticles) d.miParticles = d.matParticles->createInstance();
    if (d.matClouds) {
        d.miClouds = d.matClouds->createInstance();
        d.noise3d = d.makeNoise3d();
        d.coverage = Texture::Builder().width(128).height(128).levels(1).sampler(Texture::Sampler::SAMPLER_2D).format(Texture::InternalFormat::R8).build(engine);
        std::vector<std::uint8_t> z(128 * 128, 64);
        d.coverage->setImage(engine, 0, ownedPixels(std::move(z), Texture::Format::R, Texture::Type::UBYTE));
        TextureSampler rep(TextureSampler::MinFilter::LINEAR, TextureSampler::MagFilter::LINEAR, TextureSampler::WrapMode::REPEAT);
        TextureSampler clampS(TextureSampler::MinFilter::LINEAR, TextureSampler::MagFilter::LINEAR, TextureSampler::WrapMode::CLAMP_TO_EDGE);
        d.miClouds->setParameter("noise3d", d.noise3d, rep);
        d.miClouds->setParameter("coverage", d.coverage, clampS);
        d.clouds = utils::EntityManager::get().create();
        Box big; big.set(float3{-1e6f}, float3{1e6f});
        RenderableManager::Builder(1).boundingBox(big).geometry(0, RenderableManager::PrimitiveType::TRIANGLES, d.boxVb, d.boxIb, 0, 36)
            .material(0, d.miClouds).castShadows(false).receiveShadows(false).culling(false).priority(6).build(engine, d.clouds);
        engine.getTransformManager().create(d.clouds);
        scene.addEntity(d.clouds);
    }
    d.worker = std::thread([&d] { d.workerLoop(); });
}

ContinentalScene::~ContinentalScene() {
    Impl& d = *d_;
    { std::lock_guard lk(d.mu); d.quit = true; }
    d.cv.notify_all();
    if (d.worker.joinable()) d.worker.join();
    auto& em = utils::EntityManager::get();
    for (auto& [k, c] : d.chunks) { (void)k; d.destroyChunk(c); }
    auto killSet = [&](InstancedSet& s) {
        if (!s.e.isNull()) { d.scene.remove(s.e); d.engine.destroy(s.e); em.destroy(s.e); }
        if (s.mi) d.engine.destroy(s.mi);
        if (s.data) d.engine.destroy(s.data);
        if (s.vb) d.engine.destroy(s.vb);
        if (s.ib) d.engine.destroy(s.ib);
    };
    for (auto& a : d.treeBark) for (auto& s : a) killSet(s);
    for (auto& a : d.treeLeaves) for (auto& s : a) killSet(s);
    killSet(d.grass);
    for (auto& a : d.rocks) for (auto& s : a) killSet(s);
    if (!d.flashLight.isNull()) { d.scene.remove(d.flashLight); d.engine.destroy(d.flashLight); em.destroy(d.flashLight); }
    if (!d.bolt.isNull()) { if (d.boltInScene) d.scene.remove(d.bolt); d.engine.destroy(d.bolt); em.destroy(d.bolt); }
    if (!d.stars.isNull()) { if (d.starsInScene) d.scene.remove(d.stars); d.engine.destroy(d.stars); em.destroy(d.stars); }
    if (!d.moon.isNull()) { if (d.moonInScene) d.scene.remove(d.moon); d.engine.destroy(d.moon); em.destroy(d.moon); }
    for (VertexBuffer* vb : {d.starVb, d.moonVb}) if (vb) d.engine.destroy(vb);
    for (IndexBuffer* ib : {d.starIb, d.moonIb}) if (ib) d.engine.destroy(ib);
    for (MaterialInstance* mi : {d.miStars, d.miMoon}) if (mi) d.engine.destroy(mi);
    for (Material* m : {d.matStars, d.matMoon}) if (m) d.engine.destroy(m);
    if (d.miBolt) d.engine.destroy(d.miBolt);
    if (d.boltVb) d.engine.destroy(d.boltVb);
    if (d.boltIb) d.engine.destroy(d.boltIb);
    if (d.matBolt) d.engine.destroy(d.matBolt);
    for (utils::Entity* e : {&d.particles, &d.clouds}) if (!e->isNull()) { d.scene.remove(*e); d.engine.destroy(*e); em.destroy(*e); }
    for (auto& [r, ib] : d.terrIb) { (void)r; d.engine.destroy(ib); }
    for (auto& [r, ib] : d.waterIb) { (void)r; d.engine.destroy(ib); }
    for (MaterialInstance* mi : {d.miTerrain, d.miWater, d.miParticles, d.miClouds}) if (mi) d.engine.destroy(mi);
    for (Texture* t : {d.rockA, d.rockD, d.barkA, d.barkD, d.noise3d, d.coverage, d.dummyInst}) if (t) d.engine.destroy(t);
    for (VertexBuffer* vb : {d.quadVb, d.boxVb}) if (vb) d.engine.destroy(vb);
    for (IndexBuffer* ib : {d.quadIb, d.boxIb}) if (ib) d.engine.destroy(ib);
    for (Material* m : {d.matTerrain, d.matLeaves, d.matWater, d.matParticles, d.matClouds}) if (m) d.engine.destroy(m);
}

bool ContinentalScene::ok() const noexcept { return d_->matTerrain && d_->matLeaves && d_->miTerrain; }

ContinentalStats ContinentalScene::stats() const noexcept { return d_->st; }

void ContinentalScene::setViewport(int width, int height, double fovDeg) {
    (void)width;
    d_->pixAngle = static_cast<float>(2.0 * std::tan(fovDeg * 0.5 * astro::kDeg) / std::max(1, height));
}

void ContinentalScene::setStars(const SkyAstro* sky, float cloudCover) {
    Impl& d = *d_;
    if (!d.miStars) return;
    auto& em = utils::EntityManager::get();
    if (!d.stars.isNull()) {
        if (d.starsInScene) d.scene.remove(d.stars);
        d.engine.destroy(d.stars); em.destroy(d.stars); d.stars = {}; d.starsInScene = false;
    }
    if (d.starVb) { d.engine.destroy(d.starVb); d.starVb = nullptr; }
    if (d.starIb) { d.engine.destroy(d.starIb); d.starIb = nullptr; }
    d.starCount = 0;
    if (!sky || !sky->valid || sky->points.empty()) return;
    struct SV { float3 p; float2 uv; float4 col; float2 cust; };
    std::vector<SV> v; v.reserve(sky->points.size() * 4);
    std::uint32_t k = 0;
    for (const SkyPoint& pt : sky->points) {
        ++k;
        if (pt.dir.y < -0.03f) continue;
        // brilho perceptual: cada magnitude vale um fator 1,74 (em vez de 2,512) — a faixa dinâmica do olho/tela
        const float att = (1.0f - skyCloudDensity(pt.dir, cloudCover)) * pt.fade;
        const float lum = static_cast<float>(std::pow(10.0, -0.24 * pt.mag)) * att;
        if (lum < 0.004f) continue;
        const float scint = 0.15f + 0.85f * (1.0f - std::clamp((pt.altDeg - 5.0f) / 40.0f, 0.0f, 1.0f));
        std::uint32_t h = k * 2654435761U; h ^= h >> 15; h *= 2246822519U; h ^= h >> 13;
        const float seed = static_cast<float>(h & 0xFFFFU) / 65535.0f;
        const float3 p{static_cast<float>(pt.dir.x * Impl::kSkyR), static_cast<float>(pt.dir.y * Impl::kSkyR), static_cast<float>(pt.dir.z * Impl::kSkyR)};
        const float4 c{pt.r * lum, pt.g * lum, pt.b * lum, 1.0f};
        for (const float2 uv : {float2{-1, -1}, float2{1, -1}, float2{-1, 1}, float2{1, 1}}) v.push_back(SV{p, uv, c, float2{seed, scint}});
    }
    const auto n = static_cast<std::uint32_t>(v.size() / 4);
    if (n == 0) return;
    std::vector<std::uint32_t> idx; idx.reserve(static_cast<std::size_t>(n) * 6);
    for (std::uint32_t i = 0; i < n; ++i) { const std::uint32_t b = i * 4; idx.insert(idx.end(), {b, b + 1, b + 2, b + 2, b + 1, b + 3}); }
    d.starVb = VertexBuffer::Builder().vertexCount(n * 4).bufferCount(1)
        .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, offsetof(SV, p), sizeof(SV))
        .attribute(VertexAttribute::UV0, 0, VertexBuffer::AttributeType::FLOAT2, offsetof(SV, uv), sizeof(SV))
        .attribute(VertexAttribute::COLOR, 0, VertexBuffer::AttributeType::FLOAT4, offsetof(SV, col), sizeof(SV))
        .attribute(VertexAttribute::CUSTOM0, 0, VertexBuffer::AttributeType::FLOAT2, offsetof(SV, cust), sizeof(SV)).build(d.engine);
    d.starVb->setBufferAt(d.engine, 0, owned(std::move(v)));
    d.starIb = IndexBuffer::Builder().indexCount(n * 6).bufferType(IndexBuffer::IndexType::UINT).build(d.engine);
    d.starIb->setBuffer(d.engine, owned(std::move(idx)));
    d.stars = em.create();
    Box big; big.set(float3{-6.0e5f}, float3{6.0e5f});
    RenderableManager::Builder(1).boundingBox(big).geometry(0, RenderableManager::PrimitiveType::TRIANGLES, d.starVb, d.starIb, 0, n * 6)
        .material(0, d.miStars).castShadows(false).receiveShadows(false).culling(false).priority(5).build(d.engine, d.stars);
    d.scene.addEntity(d.stars); d.starsInScene = true;
    d.starCount = static_cast<int>(n);
}

bool ContinentalScene::waitIdle(int maxMs) {
    const auto t0 = std::chrono::steady_clock::now();
    for (;;) {
        { std::lock_guard lk(d_->mu); if (d_->jobs.empty() && d_->busy.load() == 0) return true; }
        if (std::chrono::steady_clock::now() - t0 > std::chrono::milliseconds(maxMs)) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

void ContinentalScene::update(const ContinentalView& v, Camera& camera, const SunState& sun, float cloudCover, float rainMmH) {
    Impl& d = *d_;
    if (!ok() || !v.world) return;
    d.world = v.world;
    ++d.frame;
    auto& tm = d.engine.getTransformManager();
    const ContinentalTier& T = v.tier;
    // relâmpagos das tempestades ativas (função pura do tempo de tela: igual em todo quadro e em todo aparelho)
    d.flash = v.weather ? meso::lightningAt(v.weather->active(), v.timeSec, v.camX, v.camY, v.world->seed()) : meso::LightningFlash{};
    static const bool noFlash = [] { const char* e = std::getenv("GIRASSOL_GFX_DEBUG"); return e && (std::atoi(e) & 512); }();   // depuração: sem relâmpagos
    if (noFlash) d.flash = meso::LightningFlash{};
    if (!d.flashLight.isNull()) {
        auto& lm = d.engine.getLightManager();
        const auto li = lm.getInstance(d.flashLight);
        // fonte na nuvem a ~3 km de altitude sobre o ponto do flash: E = I / d² ≈ 2 klux a 5 km para brilho 1
        // (o céu inteiro também clareia pelo IBL no backend)
        const float3 at{static_cast<float>(d.flash.x - v.camX), static_cast<float>(3000.0 - v.camZ), static_cast<float>(-(d.flash.y - v.camY))};
        lm.setPosition(li, at);
        lm.setIntensityCandela(li, static_cast<float>(std::min(d.flash.intensity, 2.0) * 2000.0 * 25.0e6));
    }
    // canal nuvem-solo (fita voltada para a câmera, na distância real: névoa e profundidade corretas)
    if (!d.bolt.isNull()) {
        const bool show = d.flash.cloudToGround && d.flash.intensity > 0.02;
        if (show) {
            const double ground = std::max(0.0, v.world->elevation(d.flash.x, d.flash.y, 20.0));
            const double baseAbs = std::max(1500.0, ground + 600.0);   // base da nuvem
            const float3 g{static_cast<float>(d.flash.x - v.camX), static_cast<float>(ground - v.camZ), static_cast<float>(-(d.flash.y - v.camY))};
            const float H = static_cast<float>(baseAbs - ground);
            // ziguezague por deslocamento do ponto médio (determinístico por descarga; as descargas de retorno de um mesmo
            // flash reusam o canal ionizado, como na natureza)
            std::uint64_t st = static_cast<std::uint64_t>(std::llround(d.flash.x)) * 0x9E3779B97F4A7C15ULL ^ static_cast<std::uint64_t>(std::llround(d.flash.y));
            auto rnd = [&st]() { st += 0x9E3779B97F4A7C15ULL; std::uint64_t z = st; z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL; z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL; z ^= z >> 31; return static_cast<float>((z >> 40) * (1.0 / 16777216.0)) * 2.0f - 1.0f; };
            std::vector<float3> P(Impl::kBoltMain);
            P.front() = g + float3{0, H, 0}; P.back() = g;
            for (int step = (Impl::kBoltMain - 1) / 2; step >= 1; step /= 2)
                for (int i = step; i < Impl::kBoltMain - 1; i += 2 * step) {
                    const auto a = static_cast<std::size_t>(i - step), b = static_cast<std::size_t>(i + step);
                    const float span = length(P[b] - P[a]);
                    P[static_cast<std::size_t>(i)] = (P[a] + P[b]) * 0.5f + float3{rnd(), rnd() * 0.3f, rnd()} * (span * 0.22f);
                }
            std::vector<float3> B(Impl::kBoltBranch);
            const float3 b0 = P[static_cast<std::size_t>(Impl::kBoltMain * 2 / 5)];
            const float3 bdir = normalize(float3{rnd(), -1.3f, rnd()});
            for (int i = 0; i < Impl::kBoltBranch; ++i) {
                const float u = static_cast<float>(i) / (Impl::kBoltBranch - 1);
                B[static_cast<std::size_t>(i)] = b0 + bdir * (u * H * 0.35f) + float3{rnd(), rnd() * 0.3f, rnd()} * (H * 0.012f * u);
            }
            struct BV { float3 p; std::uint8_t c[4]; };
            std::vector<BV> verts;
            verts.reserve(static_cast<std::size_t>(Impl::kBoltMain + Impl::kBoltBranch) * 3);
            auto ribbon = [&](const std::vector<float3>& L, float bright) {
                for (std::size_t i = 0; i < L.size(); ++i) {
                    const float3 q = L[i], seg = normalize(L[std::min(i + 1, L.size() - 1)] - L[i > 0 ? i - 1 : 0] + float3{0, 1e-4f, 0});
                    const float dist = length(q);
                    const float w = std::max(2.5f, dist * 0.0028f);   // ~1,5 pixel a qualquer distância
                    float3 side = cross(seg, q / std::max(dist, 1.0f));
                    side = length(side) > 1e-4f ? normalize(side) * w : float3{w, 0, 0};
                    const auto a = static_cast<std::uint8_t>(std::clamp(bright, 0.0f, 1.0f) * 255);
                    verts.push_back({q - side, {255, 255, 255, 0}});
                    verts.push_back({q, {255, 255, 255, a}});
                    verts.push_back({q + side, {255, 255, 255, 0}});
                }
            };
            ribbon(P, 1.0f); ribbon(B, 0.6f);
            d.boltVb->setBufferAt(d.engine, 0, owned(std::move(verts)));
            d.miBolt->setParameter("intensity", static_cast<float>(std::min(d.flash.intensity, 2.0)));
            if (!d.boltInScene) { d.scene.addEntity(d.bolt); d.boltInScene = true; }
        } else if (d.boltInScene) { d.scene.remove(d.bolt); d.boltInScene = false; }
    }
    // ── Lua: disco no tamanho angular real, quadro (oeste, norte celeste, para o observador)
    if (d.miMoon && !d.moon.isNull()) {
        const bool up = sun.ephemeris && sun.moonAltDeg > -1.5f && sun.moonIllum > 0.003f;
        if (up) {
            const float3 f = normalize(float3{sun.moonDir.x, sun.moonDir.y, sun.moonDir.z});
            const astro::V3 ncpV = astro::dirFromHz(0.0, v.latDeg, v.mirrorNS);
            float3 ncp{static_cast<float>(ncpV.x), static_cast<float>(ncpV.y), static_cast<float>(ncpV.z)};
            float3 north = ncp - f * dot(ncp, f);
            north = length(north) > 1e-5f ? normalize(north) : float3{0, 1, 0};
            const float3 west = v.mirrorNS ? -cross(f, north) : cross(f, north);
            const float3 toward = -f;
            const float hs = static_cast<float>(Impl::kSkyR * std::tan(static_cast<double>(sun.moonSemiDeg) * astro::kDeg));
            const float3 c = f * static_cast<float>(Impl::kSkyR);
            const mat4f M{float4{west * hs, 0.0f}, float4{north * hs, 0.0f}, float4{toward * hs, 0.0f}, float4{c, 1.0f}};
            tm.setTransform(tm.getInstance(d.moon), M);
            const float3 sd{sun.sunDir.x, sun.sunDir.y, sun.sunDir.z};
            d.miMoon->setParameter("sunLocal", float3{dot(sd, west), dot(sd, north), dot(sd, toward)});
            const astro::SunLight ext = astro::sunLight(std::max(static_cast<double>(sun.moonAltDeg), 0.0));
            const float clouds = 1.0f - 0.92f * skyCloudDensity(Vec3f{f.x, f.y, f.z}, cloudCover);
            const float L = 10000.0f * clouds * std::clamp((sun.moonAltDeg + 1.5f) / 2.0f, 0.0f, 1.0f);
            d.miMoon->setParameter("tint", float3{ext.r * L, ext.g * L, ext.b * L});
            d.miMoon->setParameter("earthshine", 0.006f * (1.0f - sun.moonIllum) * (1.0f - sun.moonIllum));
            if (!d.moonInScene) { d.scene.addEntity(d.moon); d.moonInScene = true; }
        } else if (d.moonInScene) { d.scene.remove(d.moon); d.moonInScene = false; }
    }
    if (d.miStars && d.starsInScene) {
        d.miStars->setParameter("pixAngle", d.pixAngle);
        d.miStars->setParameter("timeSec", static_cast<float>(v.timeSec));
        d.miStars->setParameter("gain", std::clamp((-sun.elevation - 0.02f) / 0.12f, 0.0f, 1.0f));
    }
    // câmera: na origem, olhando pela direção (yaw 0 = norte = −Z)
    const double cp = std::cos(v.pitch), spch = std::sin(v.pitch);
    const float3 fwd{static_cast<float>(std::sin(v.yaw) * cp), static_cast<float>(spch), static_cast<float>(-std::cos(v.yaw) * cp)};
    camera.lookAt(float3{0, 0, 0}, fwd, float3{0, 1, 0});
    // instantâneo da física local (a cada 2 s)
    if (v.local && v.timeSec - d.snapTime > 2.0) {
        auto s = std::make_shared<LocalSnap>();
        s->x0 = v.local->originX(); s->y0 = v.local->originY(); s->valid = true;
        const std::size_t n = static_cast<std::size_t>(phys::kN) * phys::kN;
        s->delta.resize(n); s->moss.resize(n); s->uv.resize(n); s->wear.resize(n);
        for (int j = 0; j < phys::kN; ++j) for (int i = 0; i < phys::kN; ++i) {
            const double x = s->x0 + (i + 0.5) * phys::kDx, y = s->y0 + (j + 0.5) * phys::kDx;
            const std::size_t k = static_cast<std::size_t>(j) * phys::kN + static_cast<std::size_t>(i);
            s->delta[k] = static_cast<float>(v.local->deltaAt(x, y)); s->moss[k] = static_cast<float>(v.local->mossAt(x, y));
            s->uv[k] = static_cast<float>(v.local->uvAt(x, y)); s->wear[k] = static_cast<float>(v.local->wearAt(x, y));
        }
        d.snap = s; d.snapTime = v.timeSec;
    }
    std::vector<SurgeSrc> surge;
    if (v.weather) for (const auto& e : v.weather->active()) if (e.type == meso::EventType::Hurricane && e.surgeM > 0) surge.push_back({e.x, e.y, e.surgeM, e.rmax});
    // ── uploads prontos (até 6 por quadro; no modo síncrono de testes, todos)
    static const bool syncMode = [] { const char* e = std::getenv("GIRASSOL_GFX_SYNC"); return e && *e == '1'; }();
    auto drain = [&](int maxUploads) {
        std::deque<Built> ready;
        { std::lock_guard lk(d.mu); for (int k = 0; k < maxUploads && !d.done.empty(); ++k) { ready.push_back(std::move(d.done.front())); d.done.pop_front(); } }
        for (auto& b : ready) { d.queued.erase(b.key); if (!d.chunks.count(b.key)) d.upload(std::move(b)); }
    };
    drain(syncMode ? 1 << 30 : 6);
    for (int pass = 0; syncMode && pass < 12; ++pass) {
        japan::LodSettings ls0; ls0.maxLevel = T.maxLodLevel; ls0.rangeFactor = T.lodRange; ls0.maxNodes = T.maxNodes;
        std::vector<Job> js;
        for (const auto& n : japan::selectLod({v.camX, v.camY, v.camZ}, ls0)) {
            const std::uint64_t key = nodeKey(n.level, n.cx, n.cy, n.size);
            if (!d.chunks.count(key) && !d.queued.count(key)) { js.push_back({key, n, japan::kNodeGrid / std::max(1, T.meshStride), d.snap, surge}); d.queued.insert(key); }
        }
        if (js.empty() && d.queued.empty()) break;
        { std::lock_guard lk(d.mu); for (auto& j : js) d.jobs.push_back(std::move(j)); d.cv.notify_all(); }
        waitIdle(120000);
        drain(1 << 30);
    }
    // ── seleção CDLOD
    japan::LodSettings ls; ls.maxLevel = T.maxLodLevel; ls.rangeFactor = T.lodRange; ls.maxNodes = T.maxNodes;
    const auto nodes = japan::selectLod({v.camX, v.camY, v.camZ}, ls);
    const int res = japan::kNodeGrid / std::max(1, T.meshStride);
    std::unordered_set<std::uint64_t> visible;
    std::unordered_set<std::uint64_t> fallback;
    int pending = 0;
    std::vector<Job> newJobs;
    for (const auto& n : nodes) {
        const std::uint64_t key = nodeKey(n.level, n.cx, n.cy, n.size);
        if (d.chunks.count(key)) { visible.insert(key); continue; }
        ++pending;
        if (!d.queued.count(key)) { newJobs.push_back({key, n, res, d.snap, surge}); d.queued.insert(key); }
        // ancestral pronto mais próximo cobre o buraco
        double cx = n.cx, cy = n.cy, size = n.size; int level = n.level;
        while (level > 0) {
            const double ps = size * 2.0;
            const double ox = japan::kDomainM * 0.5 - 1.5 * japan::kRootNodeM;
            const double pcx = ox + (std::floor((cx - ox) / ps) + 0.5) * ps, pcy = ox + (std::floor((cy - ox) / ps) + 0.5) * ps;
            cx = pcx; cy = pcy; size = ps; --level;
            const std::uint64_t pk = nodeKey(level, cx, cy, size);
            if (d.chunks.count(pk)) { fallback.insert(pk); break; }
        }
        if (level == 0 && !d.chunks.count(nodeKey(0, cx, cy, size)) && !d.queued.count(nodeKey(0, cx, cy, size))) {
            japan::LodNode root{cx, cy, size, 0};
            newJobs.push_back({nodeKey(0, cx, cy, size), root, 16, d.snap, surge}); d.queued.insert(nodeKey(0, cx, cy, size));
        }
    }
    if (!newJobs.empty()) {
        // mais perto primeiro
        std::sort(newJobs.begin(), newJobs.end(), [&](const Job& a, const Job& b) {
            return std::hypot(a.node.cx - v.camX, a.node.cy - v.camY) - a.node.size < std::hypot(b.node.cx - v.camX, b.node.cy - v.camY) - b.node.size;
        });
        std::lock_guard lk(d.mu);
        for (auto& j : newJobs) d.jobs.push_back(std::move(j));
        d.cv.notify_all();
    }
    // nós prontos cujo ancestral está em fallback não são desenhados (evita sobreposição)
    for (auto it = visible.begin(); it != visible.end();) {
        const Chunk& c = d.chunks[*it];
        bool covered = false;
        double cx = c.node.cx, cy = c.node.cy, size = c.node.size; int level = c.node.level;
        const double ox = japan::kDomainM * 0.5 - 1.5 * japan::kRootNodeM;
        while (level > 0 && !covered) {
            const double ps = size * 2.0;
            cx = ox + (std::floor((cx - ox) / ps) + 0.5) * ps; cy = ox + (std::floor((cy - ox) / ps) + 0.5) * ps; size = ps; --level;
            covered = fallback.count(nodeKey(level, cx, cy, size)) > 0;
        }
        it = covered ? visible.erase(it) : std::next(it);
    }
    for (auto k : fallback) visible.insert(k);
    // ── transformações RTE e cena
    long long tris = 0; int waterNodes = 0;
    for (auto& [key, c] : d.chunks) {
        const bool show = visible.count(key) > 0;
        if (show) {
            const mat4f M = mat4f::translation(float3{static_cast<float>(c.node.cx - v.camX), static_cast<float>(-v.camZ), static_cast<float>(-(c.node.cy - v.camY))});
            tm.setTransform(tm.getInstance(c.e), M);
            if (!c.we.isNull()) {
                const mat4f MW = c.sea ? mat4f::translation(float3{static_cast<float>(c.node.cx - v.camX), static_cast<float>(v.tideM - v.camZ), static_cast<float>(-(c.node.cy - v.camY))}) : M;
                tm.setTransform(tm.getInstance(c.we), MW); ++waterNodes;
            }
            if (!c.inScene) { d.scene.addEntity(c.e); if (!c.we.isNull()) d.scene.addEntity(c.we); c.inScene = true; }
            c.lastFrame = d.frame;
            tris += static_cast<long long>(c.res) * c.res * 2;
        } else if (c.inScene) {
            d.scene.remove(c.e); if (!c.we.isNull()) d.scene.remove(c.we); c.inScene = false;
        }
    }
    // LRU: descarta chunks invisíveis há muito tempo (mantém as raízes)
    if (d.chunks.size() > 1400) {
        for (auto it = d.chunks.begin(); it != d.chunks.end();) {
            if (!it->second.inScene && it->second.node.level > 0 && d.frame - it->second.lastFrame > 120) { d.destroyChunk(it->second); it = d.chunks.erase(it); }
            else ++it;
        }
    }
    // ── materiais por quadro
    const auto t = static_cast<float>(std::fmod(v.timeSec, 3600.0));
    double wu = 0, wv = 0, ww = 0;
    if (v.weather) v.weather->windAt(v.camX, v.camY, 10.0, wu, wv, ww);
    const float windSpeed = static_cast<float>(std::hypot(wu, wv));
    const float3 windF{static_cast<float>(wu) * 0.03f, 0.0f, static_cast<float>(-wv) * 0.03f};
    const double snowLine = std::max(2400.0, 3400.0 - 400.0 * std::sin(6.2831853 * (v.timeSec / 86400.0 / 365.0)));
    d.miTerrain->setParameter("pomSteps", T.pomSteps);
    d.miTerrain->setParameter("snowLine", static_cast<float>(snowLine));
    d.miTerrain->setParameter("wetness", std::clamp(rainMmH / 6.0f, 0.0f, 1.0f));
    d.miTerrain->setParameter("timeSec", t);
    d.miTerrain->setParameter("camAlt", static_cast<float>(v.camZ));
    d.miTerrain->setParameter("tide", static_cast<float>(v.tideM));
    // cáusticas no leito raso: proporcionais ao sol direto (somem com o céu encoberto e à noite)
    d.miTerrain->setParameter("caustics", std::clamp(sun.elevation * 3.0f, 0.0f, 1.0f) * std::clamp(1.0f - cloudCover, 0.0f, 1.0f));
    d.miTerrain->setParameter("wind", float3{0});
    d.miTerrain->setParameter("vortex", float4{0, 0, 0, 1});
    d.miTerrain->setParameter("vortexStrength", 0.0f);
    if (d.miWater) {
        d.miWater->setParameter("timeSec", t);
        d.miWater->setParameter("windSpeed", std::max(windSpeed, 3.0f));
        d.miWater->setParameter("windDir", float2{static_cast<float>(wu), static_cast<float>(wv)});
        d.miWater->setParameter("rain", rainMmH);
        d.miWater->setParameter("tide", static_cast<float>(v.tideM));
        d.miWater->setParameter("sunDir", normalize(float3{sun.dir.x, sun.dir.y, sun.dir.z}));
    }
    // vórtice mais próximo (tornado ou tromba) para vegetação, partículas e nuvens
    const meso::SevereEvent* vortex = nullptr; double vd = 1e18;
    if (v.weather) for (const auto& e : v.weather->active()) if (e.type != meso::EventType::Hurricane) {
        const double dd = std::hypot(e.x - v.camX, e.y - v.camY); if (dd < vd) { vd = dd; vortex = &e; }
    }
    // ── vegetação: recoloca quando a câmera anda
    if (std::hypot(v.camX - d.vegOriginX - 32.0, v.camY - d.vegOriginY - 32.0) > 96.0) d.placeVegetation(v);
    if (std::hypot(v.camX - d.grassOriginX - 8.0, v.camY - d.grassOriginY - 8.0) > 24.0) d.placeGrass(v);
    auto setVeg = [&](InstancedSet& s, double ox, double oy) {
        if (s.e.isNull()) return;
        tm.setTransform(tm.getInstance(s.e), mat4f::translation(float3{static_cast<float>(ox - v.camX), static_cast<float>(-v.camZ), static_cast<float>(-(oy - v.camY))}));
        s.mi->setParameter("timeSec", t);
        s.mi->setParameter("wind", windF);
        float4 vx{0, 0, 0, 1}; float vs = 0;
        if (vortex && vd < 3000.0) {
            vx = float4{static_cast<float>(vortex->x - ox), static_cast<float>(v.world->elevation(vortex->x, vortex->y, 50.0)), static_cast<float>(-(vortex->y - oy)), static_cast<float>(vortex->vortex.coreRadius)};
            vs = static_cast<float>(vortex->vmax * 0.06);
        }
        s.mi->setParameter("vortex", vx);
        s.mi->setParameter("vortexStrength", vs);
        if (s.isLeaves) s.mi->setParameter("waveOrigin", float2{static_cast<float>(std::fmod(ox, 512.0)), static_cast<float>(std::fmod(-oy, 512.0))});
    };
    for (int sp = 0; sp < 3; ++sp) for (int lod = 0; lod < 2; ++lod) {
        setVeg(d.treeBark[sp][lod], d.vegOriginX, d.vegOriginY);
        setVeg(d.treeLeaves[sp][lod], d.vegOriginX, d.vegOriginY);
        if (!d.treeBark[sp][lod].e.isNull()) {
            d.treeBark[sp][lod].mi->setParameter("pomSteps", std::max(1, T.pomSteps / 2));
            d.treeBark[sp][lod].mi->setParameter("snowLine", 1e9f);
            d.treeBark[sp][lod].mi->setParameter("wetness", std::clamp(rainMmH / 6.0f, 0.0f, 1.0f));
        }
    }
    setVeg(d.grass, d.grassOriginX, d.grassOriginY);
    for (auto& a : d.rocks) for (auto& rs : a) {
        setVeg(rs, d.vegOriginX, d.vegOriginY);
        if (!rs.e.isNull()) { rs.mi->setParameter("wetness", std::clamp(rainMmH / 6.0f, 0.0f, 1.0f)); rs.mi->setParameter("pomSteps", 0); rs.mi->setParameter("snowLine", 1e9f); }
    }
    // ── partículas de detritos/spray
    auto& em = utils::EntityManager::get();
    const int wantParticles = vortex && vd < 25000.0 ? std::clamp(T.instanceBudget / 200, 400, 3000) : 0;
    if (wantParticles != d.particleCount) {
        if (!d.particles.isNull()) { d.scene.remove(d.particles); d.engine.destroy(d.particles); em.destroy(d.particles); d.particles = {}; }
        d.particleCount = wantParticles;
        if (wantParticles > 0 && d.miParticles) {
            d.particles = em.create();
            Box big; big.set(float3{-3e4f}, float3{3e4f});
            RenderableManager::Builder(1).boundingBox(big).geometry(0, RenderableManager::PrimitiveType::TRIANGLES, d.quadVb, d.quadIb, 0, 6)
                .material(0, d.miParticles).instances(static_cast<std::size_t>(wantParticles)).castShadows(false).receiveShadows(false).culling(false).build(d.engine, d.particles);
            d.engine.getTransformManager().create(d.particles);
            d.scene.addEntity(d.particles);
        }
    }
    float4 vortexRel{0, 0, 0, 1}, vortexInfo{0, 0, 0, 0};
    if (vortex) {
        const double gz = std::max(0.0, v.world->elevation(vortex->x, vortex->y, 50.0));
        vortexRel = float4{static_cast<float>(vortex->x - v.camX), static_cast<float>(gz - v.camZ), static_cast<float>(-(vortex->y - v.camY)), static_cast<float>(vortex->vortex.coreRadius)};
        vortexInfo = float4{static_cast<float>(vortex->vmax), vortex->type == meso::EventType::Waterspout ? 2.0f : 1.0f, static_cast<float>(vortex->sprayHeight), vd < 60000.0 ? 1.0f : 0.0f};
    }
    const float light = std::clamp(sun.elevation * 2.0f + 0.15f, 0.05f, 1.0f);
    if (d.miParticles && d.particleCount > 0) {
        d.miParticles->setParameter("vortex", vortexRel);
        d.miParticles->setParameter("info", float4{vortexInfo.x, vortexInfo.y, vortexInfo.z, 320.0f});
        d.miParticles->setParameter("timeSec", t);
        d.miParticles->setParameter("light", float3{light});
    }
    // ── nuvens volumétricas
    if (d.miClouds) {
        d.updateCoverage(v);
        // caixa ao redor da câmera: 60 km de raio, do chão até 12 km
        tm.setTransform(tm.getInstance(d.clouds), mat4f::scaling(float3{60000.0f, 12000.0f, 60000.0f}));
        const Vec3f sd = sun.moon ? Vec3f{-sun.dir.x, -sun.dir.y, -sun.dir.z} : sun.dir;
        d.miClouds->setParameter("camAbs", float3{static_cast<float>(v.camX / 1000.0), static_cast<float>(v.camY / 1000.0), static_cast<float>(v.camZ)});
        d.miClouds->setParameter("sunDir", normalize(float3{sd.x, sd.y, sd.z}));
        const float lux = std::max(0.02f, sun.lux / 110000.0f);
        d.miClouds->setParameter("sunColor", float3{sun.r * lux, sun.g * lux, sun.b * lux});
        d.miClouds->setParameter("steps", T.volumetricSteps);
        d.miClouds->setParameter("vortex", vortexRel);
        d.miClouds->setParameter("vortexInfo", vortexInfo);
        const meso::LightningFlash& F = d.flash;
        const double fg = std::max(0.0, v.world->elevation(F.x, F.y, 50.0));
        d.miClouds->setParameter("lightning", static_cast<float>(std::min(F.intensity, 2.0)));
        d.miClouds->setParameter("flashPos", float4{static_cast<float>(F.x - v.camX), static_cast<float>(fg - v.camZ), static_cast<float>(-(F.y - v.camY)), F.cloudToGround ? 1.0f : 0.0f});
        d.miClouds->setParameter("timeSec", t);
        d.miClouds->setParameter("globalCover", std::clamp(cloudCover * 0.6f, 0.0f, 1.0f));
    }
    d.st.nodes = static_cast<int>(visible.size());
    d.st.nodesPending = pending + static_cast<int>(d.queued.size());
    d.st.waterNodes = waterNodes;
    d.st.triangles = tris;
    d.st.trees = d.treesPlaced;
    d.st.leaves = d.leavesIndividualPlaced;
    d.st.leafCards = d.leavesPlaced;
    d.st.grassBlades = d.bladesPlaced;
    d.st.debris = d.particleCount;
    d.st.rocks = d.rocksPlaced;
    d.st.lightning = d.flash.intensity;
    d.st.lightningRatePerMin = d.flash.ratePerMin;
    d.st.lightningCloudToGround = d.flash.cloudToGround && d.flash.intensity > 0.02;
    d.st.stars = d.starsInScene ? d.starCount : 0;
    d.st.moonVisible = d.moonInScene;
}

} // namespace girassol::gfx
#endif
