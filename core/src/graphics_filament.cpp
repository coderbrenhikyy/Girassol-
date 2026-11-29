// Projeto Girassol v3.1.0 — graphics_filament.cpp (Lote 3, fechamento)
// Backend Google Filament (Vulkan → OpenGL ES) para a aba Mundo. Compilado com -DGIRASSOL_WITH_FILAMENT=ON e
// -DFILAMENT_DIR=<distribuição binária fixada (v1.81.0)>, baixada e cacheada pelo CI (tools/fetch_native_deps.sh).
//  • Android: superfície ANativeWindow (SurfaceView) → Vulkan; se indisponível, OpenGL ES 3.
//  • Host/CI: nativeWindow == nullptr ⇒ Backend::NOOP + swapchain headless — valida criação de engine,
//    buffers de vértice/índice, plano gráfico (resolução dinâmica, bloom, MSAA, TAA, sombras) e o laço
//    beginFrame/render/endFrame sem GPU.
// Materiais: app/src/main/materials/*.mat → `matc` (CI) → assets/materials/*.filamat → setMaterialDir().
#if defined(GIRASSOL_WITH_FILAMENT)
#include <cstdlib>
#include "girassol/detmath.hpp"
#include "girassol/graphics.hpp"

#include <filament/Camera.h>
#include <filament/ColorGrading.h>
#include <filament/Engine.h>
#include <filament/IndexBuffer.h>
#include <filament/LightManager.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderableManager.h>
#include <filament/Renderer.h>
#include <filament/Scene.h>
#include <filament/Skybox.h>
#include <filament/SwapChain.h>
#include <filament/ToneMapper.h>
#include <filament/TransformManager.h>
#include <filament/VertexBuffer.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <math/mat4.h>
#include <math/vec3.h>
#include <utils/EntityManager.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <vector>

namespace girassol::gfx {
namespace {
using namespace filament;
using namespace filament::math;

std::vector<std::uint8_t> readAll(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

struct TerrainVertex { float3 pos; float4 tangents; float4 color; };

/// Upload assíncrono seguro: o Filament consome o buffer em outra thread; entregamos uma cópia no heap
/// liberada pelo callback (o vetor de origem pode mudar no quadro seguinte sem corrida de dados).
template <class T> backend::BufferDescriptor ownedCopy(const std::vector<T>& v) {
    auto* heap = new std::vector<T>(v);
    return backend::BufferDescriptor(heap->data(), heap->size() * sizeof(T),
                                     [](void*, size_t, void* user) { delete static_cast<std::vector<T>*>(user); }, heap);
}

class FilamentBackend final : public IRenderBackend {
public:
    const char* name() const override { return headless_ ? "filament-noop" : "filament"; }

    void setMaterialDir(const std::string& dir) override { materialDir_ = dir; }

    bool attach(void* nativeWindow, int width, int height) override {
        if (engine_) detach();
        if (width <= 0 || height <= 0) return false;
        headless_ = nativeWindow == nullptr;
        if (headless_) {
            engine_ = Engine::create(Engine::Backend::NOOP);
        } else {
            // Compatibilidade de drivers (Mali/Adreno/PowerVR/Xclipse): OpenGL ES 3 é o padrão porque é o caminho mais
            // testado em SoCs ARM; o Vulkan só é tentado quando o app o autoriza (GIRASSOL_GFX_BACKEND=vulkan), pois um
            // driver Vulkan defeituoso derruba o processo com SIGSEGV, o que nenhum try/catch captura.
            const char* pref = std::getenv("GIRASSOL_GFX_BACKEND");
            const bool vulkanFirst = pref != nullptr && std::string(pref) == "vulkan";
            if (vulkanFirst) engine_ = Engine::create(Engine::Backend::VULKAN);
            if (!engine_) engine_ = Engine::create(Engine::Backend::OPENGL);
            if (!engine_ && !vulkanFirst) engine_ = Engine::create(Engine::Backend::VULKAN);
        }
        if (!engine_) return false;
        swap_ = headless_ ? engine_->createSwapChain(static_cast<uint32_t>(width), static_cast<uint32_t>(height), 0)
                          : engine_->createSwapChain(nativeWindow);
        renderer_ = engine_->createRenderer();
        scene_ = engine_->createScene();
        view_ = engine_->createView();
        cameraEntity_ = utils::EntityManager::get().create();
        camera_ = engine_->createCamera(cameraEntity_);
        if (!swap_ || !renderer_ || !scene_ || !view_ || !camera_) { detach(); return false; }
        view_->setScene(scene_);
        view_->setCamera(camera_);
        resize(width, height);
        skybox_ = Skybox::Builder().color({0.0f, 0.0f, 0.0f, 1.0f}).build(*engine_);   // OLED preto puro
        scene_->setSkybox(skybox_);
        sun_ = utils::EntityManager::get().create();
        LightManager::Builder(LightManager::Type::SUN).color({1.0f, 0.96f, 0.88f}).intensity(110000.0f)
            .direction({0.3f, -1.0f, -0.4f}).castShadows(true).build(*engine_, sun_);
        scene_->addEntity(sun_);
        if (!materialDir_.empty()) {
            const auto blob = readAll(materialDir_ + "/terrain.filamat");
            if (!blob.empty()) {
                material_ = Material::Builder().package(blob.data(), blob.size()).build(*engine_);
                if (material_) instance_ = material_->createInstance();
            }
        }
        return true;
    }

    void resize(int width, int height) override {
        if (!view_ || !camera_ || width <= 0 || height <= 0) return;
        width_ = width; height_ = height;
        view_->setViewport({0, 0, static_cast<uint32_t>(width), static_cast<uint32_t>(height)});
        camera_->setProjection(55.0, static_cast<double>(width) / std::max(1, height), 0.5, 4000.0, Camera::Fov::VERTICAL);
    }

    void applyPlan(const GraphicsPlan& p) override {
        plan_ = p;
        vegetationDirty_ = true;
        wildlifeDirty_ = true;
        environmentDirty_ = true;
        if (!view_) return;
        View::DynamicResolutionOptions dr;
        dr.enabled = p.renderScale < 0.99;
        const float rs = static_cast<float>(std::clamp(p.renderScale, 0.25, 1.0));
        dr.minScale = {rs, rs};
        dr.maxScale = {1.0f, 1.0f};
        dr.quality = p.upscaler == Upscaler::GsrTemporal ? QualityLevel::HIGH : QualityLevel::MEDIUM;   // FSR1 em HIGH+
        view_->setDynamicResolutionOptions(dr);
        View::BloomOptions bloom; bloom.enabled = p.bloom > 0.01; bloom.strength = static_cast<float>(0.12 * p.bloom); bloom.threshold = true;
        view_->setBloomOptions(bloom);
        View::MultiSampleAntiAliasingOptions msaa; msaa.enabled = p.msaa > 1; msaa.sampleCount = static_cast<uint8_t>(std::clamp(p.msaa, 1, 8));
        view_->setMultiSampleAntiAliasingOptions(msaa);
        View::TemporalAntiAliasingOptions taa; taa.enabled = p.upscaler == Upscaler::GsrTemporal;
        view_->setTemporalAntiAliasingOptions(taa);
        View::VignetteOptions vig; vig.enabled = true; vig.midPoint = 0.6f; vig.feather = 0.6f;
        view_->setVignetteOptions(vig);
        view_->setShadowingEnabled(p.shadowMapSize >= 512);
        if (!grading_) {
            // Curva fílmica (base da emulação Kodak 2383 / Dehancer; grão e halação ficam no pós AGSL do Compose)
            FilmicToneMapper filmic;
            grading_ = ColorGrading::Builder().toneMapper(&filmic).contrast(1.12f).saturation(0.95f).build(*engine_);
            view_->setColorGrading(grading_);
        }
    }

    bool render(const FrameData& f) override {
        if (!engine_ || f.side <= 1) return false;
        const std::size_t n = static_cast<std::size_t>(f.side) * static_cast<std::size_t>(f.side);
        if (f.heights.size() != n || f.biomass.size() != n || f.water.size() != n || f.fire.size() != n) return false;
        if ((!f.faunaDensity.empty() && f.faunaDensity.size() != n) ||
            (!f.faunaKind.empty() && f.faunaKind.size() != n) ||
            (!f.structureKind.empty() && f.structureKind.size() != n)) return false;
        for (float h : f.heights) if (!std::isfinite(h)) return false;
        if (f.side != meshSide_) {
            buildTerrain(f);
            vegetationDirty_ = true;
            wildlifeDirty_ = true;
            environmentDirty_ = true;
        } else if (f.tick != terrainDataTick_ || f.stateRevision != terrainRevision_) {
            updateColors(f);
        }
        if (vegetationDirty_ || f.stateRevision != vegetationRevision_ ||
            (f.tick >= 0 && (vegetationTick_ < 0 || f.tick / 6 != vegetationTick_ / 6))) buildVegetation(f);
        if (wildlifeDirty_ || f.stateRevision != wildlifeRevision_ ||
            (f.tick >= 0 && (wildlifeTick_ < 0 || f.tick / 6 != wildlifeTick_ / 6))) buildWildlife(f);
        if (environmentDirty_ || f.stateRevision != environmentRevision_ ||
            (f.tick >= 0 && (environmentTick_ < 0 || f.tick / 6 != environmentTick_ / 6))) {
            buildWater(f);
            buildStructures(f);
            environmentTick_ = f.tick;
            environmentRevision_ = f.stateRevision;
            environmentDirty_ = false;
        }
        const float el = std::clamp(f.sunElevation, -1.0f, 1.0f);
        auto& lm = engine_->getLightManager();
        if (auto li = lm.getInstance(sun_); li.isValid()) {
            lm.setDirection(li, normalize(float3{0.3f, -std::max(0.05f, el), -0.4f}));
            lm.setIntensity(li, 110000.0f * std::max(0.02f, el));
        }
        camera_->lookAt({f.cameraX, f.cameraZ, f.cameraY}, {f.targetX, f.targetZ, f.targetY}, {0, 1, 0});
        if (renderer_->beginFrame(swap_)) {
            renderer_->render(view_);
            renderer_->endFrame();
            ++frames_;
            return true;
        }
        return false;
    }

    void detach() override {
        if (!engine_) return;
        auto& em = utils::EntityManager::get();
        if (!terrain_.isNull()) { scene_->remove(terrain_); engine_->destroy(terrain_); em.destroy(terrain_); terrain_ = {}; }
        destroyVegetation();
        destroyWildlife();
        destroyWater();
        destroyStructures();
        if (vb_) engine_->destroy(vb_);
        if (ib_) engine_->destroy(ib_);
        if (instance_) engine_->destroy(instance_);
        if (material_) engine_->destroy(material_);
        if (grading_) engine_->destroy(grading_);
        if (!sun_.isNull()) { engine_->destroy(sun_); em.destroy(sun_); sun_ = {}; }
        if (skybox_) engine_->destroy(skybox_);
        if (!cameraEntity_.isNull()) { engine_->destroyCameraComponent(cameraEntity_); em.destroy(cameraEntity_); cameraEntity_ = {}; }
        if (view_) engine_->destroy(view_);
        if (scene_) engine_->destroy(scene_);
        if (renderer_) engine_->destroy(renderer_);
        if (swap_) engine_->destroy(swap_);
        Engine::destroy(&engine_);
        engine_ = nullptr; swap_ = nullptr; renderer_ = nullptr; scene_ = nullptr; view_ = nullptr; camera_ = nullptr;
        skybox_ = nullptr; material_ = nullptr; instance_ = nullptr; grading_ = nullptr; vb_ = nullptr; ib_ = nullptr;
        meshSide_ = 0;
        terrainDataTick_ = -1;
        vegetationTick_ = -1;
        vegetationDirty_ = true;
        verts_.clear(); indices_.clear();
        vegetationVerts_.clear(); vegetationIndices_.clear();
        wildlifeVerts_.clear(); wildlifeIndices_.clear();
        waterVerts_.clear(); waterIndices_.clear();
        structuresVerts_.clear(); structuresIndices_.clear();
        environmentTick_ = -1; environmentRevision_ = 0; environmentDirty_ = true;
        wildlifeTick_ = -1; wildlifeRevision_ = 0; wildlifeDirty_ = true;
    }

    std::uint64_t framesRendered() const override { return frames_; }
    ~FilamentBackend() override { detach(); }

private:
    static float4 colorFor(const FrameData& f, std::size_t k) {
        const float w = f.water[k], b = std::clamp(f.biomass[k] / 25.0f, 0.0f, 1.0f), fi = std::clamp(f.fire[k], 0.0f, 1.0f);
        float3 c = float3{0.32f, 0.27f, 0.20f} * (1 - b) + float3{0.10f, 0.32f, 0.12f} * b;
        if (w > 0.5f) c = {0.05f, 0.16f, 0.30f};
        c = c * (1 - fi) + float3{1.0f, 0.35f, 0.05f} * fi;
        return {c, 1.0f};
    }

    static std::uint64_t cellHash(int x, int y) noexcept {
        std::uint64_t h = static_cast<std::uint32_t>(x) * 0x9E3779B185EBCA87ULL;
        h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(y)) * 0xC2B2AE3D27D4EB4FULL;
        h ^= h >> 30; h *= 0xBF58476D1CE4E5B9ULL; h ^= h >> 27;
        h *= 0x94D049BB133111EBULL; return h ^ (h >> 31);
    }

    static void appendVertex(std::vector<TerrainVertex>& vertices, float3 position, float4 color) {
        TerrainVertex v{};
        v.pos = position;
        v.tangents = {0.0f, 0.0f, 0.0f, 1.0f};
        v.color = color;
        vertices.push_back(v);
    }

    static void appendTree(std::vector<TerrainVertex>& vertices, std::vector<uint32_t>& indices,
                           float x, float z, float ground, float biomass, float fire, std::uint64_t seed) {
        const float height = std::clamp(1.25f + biomass * 0.105f, 1.45f, 4.1f);
        const float trunkHeight = height * 0.38f;
        const float trunkRadius = std::clamp(height * 0.028f, 0.045f, 0.115f);
        constexpr int trunkSides = 6;
        const auto trunkStart = static_cast<uint32_t>(vertices.size());
        for (int ring = 0; ring < 2; ++ring) {
            const float y = ground + (ring == 0 ? 0.0f : trunkHeight);
            const float radius = trunkRadius * (ring == 0 ? 1.28f : 0.82f);
            for (int side = 0; side < trunkSides; ++side) {
                const float angle = 6.28318530718f * static_cast<float>(side) / static_cast<float>(trunkSides);
                appendVertex(vertices, {x + girassol::dm::cos(angle) * radius, y, z + girassol::dm::sin(angle) * radius},
                             {0.22f, 0.13f, 0.075f, 1.0f});
            }
        }
        for (int side = 0; side < trunkSides; ++side) {
            const uint32_t a = trunkStart + static_cast<uint32_t>(side);
            const uint32_t b = trunkStart + static_cast<uint32_t>((side + 1) % trunkSides);
            const uint32_t c = trunkStart + static_cast<uint32_t>(trunkSides + side);
            const uint32_t d = trunkStart + static_cast<uint32_t>(trunkSides + (side + 1) % trunkSides);
            indices.insert(indices.end(), {a, c, b, b, c, d});
        }

        // Copa elipsoidal low-poly, com variação cromática determinística por árvore.
        constexpr int rings = 5;
        constexpr int segments = 8;
        const float crownHeight = height * 0.67f;
        const float crownRadius = height * 0.24f;
        const float centerY = ground + trunkHeight + crownHeight * 0.48f;
        const float jitter = 0.88f + static_cast<float>((seed >> 16) & 0xFFu) / 255.0f * 0.18f;
        const float heat = std::clamp(fire, 0.0f, 1.0f);
        const float3 foliage = float3{0.055f, 0.24f, 0.065f} * jitter * (1.0f - heat * 0.62f)
                             + float3{0.62f, 0.18f, 0.035f} * heat;
        const uint32_t crownStart = static_cast<uint32_t>(vertices.size());
        for (int ring = 0; ring <= rings; ++ring) {
            const float latitude = -1.57079632679f + 3.14159265359f * static_cast<float>(ring) / static_cast<float>(rings);
            const float ringRadius = girassol::dm::cos(latitude);
            const float y = centerY + girassol::dm::sin(latitude) * crownHeight * 0.52f;
            for (int segment = 0; segment < segments; ++segment) {
                const float angle = 6.28318530718f * static_cast<float>(segment) / static_cast<float>(segments);
                const float shade = 0.90f + 0.10f * static_cast<float>((seed >> (segment % 8)) & 1u);
                appendVertex(vertices,
                    {x + girassol::dm::cos(angle) * crownRadius * ringRadius, y, z + girassol::dm::sin(angle) * crownRadius * 0.82f * ringRadius},
                    {foliage * shade, 1.0f});
            }
        }
        for (int ring = 0; ring < rings; ++ring) {
            for (int segment = 0; segment < segments; ++segment) {
                const uint32_t a = crownStart + static_cast<uint32_t>(ring * segments + segment);
                const uint32_t b = crownStart + static_cast<uint32_t>(ring * segments + (segment + 1) % segments);
                const uint32_t c = a + static_cast<uint32_t>(segments);
                const uint32_t d = b + static_cast<uint32_t>(segments);
                indices.insert(indices.end(), {a, c, b, b, c, d});
            }
        }
    }

    void destroyVegetation() {
        if (!engine_) return;
        auto& em = utils::EntityManager::get();
        if (!vegetation_.isNull()) {
            scene_->remove(vegetation_);
            engine_->destroy(vegetation_);
            em.destroy(vegetation_);
            vegetation_ = {};
        }
        if (vegetationVb_) { engine_->destroy(vegetationVb_); vegetationVb_ = nullptr; }
        if (vegetationIb_) { engine_->destroy(vegetationIb_); vegetationIb_ = nullptr; }
    }

    void buildVegetation(const FrameData& f) {
        destroyVegetation();
        const std::size_t cells = static_cast<std::size_t>(f.side) * static_cast<std::size_t>(f.side);
        const std::size_t budget = static_cast<std::size_t>(std::clamp(256.0 + plan_.vegetationDensity * 2048.0, 256.0, 2304.0));
        const int spacing = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(cells) / static_cast<double>(budget)))));
        vegetationVerts_.clear();
        vegetationIndices_.clear();
        const std::size_t estimatedTrees = std::min<std::size_t>(budget, cells / static_cast<std::size_t>(spacing * spacing) + 1);
        vegetationVerts_.reserve(estimatedTrees * 60);
        vegetationIndices_.reserve(estimatedTrees * 276);
        for (int y = spacing / 2; y < f.side; y += spacing) {
            for (int x = spacing / 2; x < f.side; x += spacing) {
                const std::size_t k = static_cast<std::size_t>(y) * static_cast<std::size_t>(f.side) + static_cast<std::size_t>(x);
                const float biomass = f.biomass[k];
                if (biomass < 3.0f || f.water[k] > 1.0f) continue;
                const std::uint64_t seed = cellHash(x, y);
                const float ox = static_cast<float>((seed >> 8) & 0xFFFFu) / 65535.0f - 0.5f;
                const float oz = static_cast<float>((seed >> 24) & 0xFFFFu) / 65535.0f - 0.5f;
                const float base = f.heights[k] * 0.004f;
                appendTree(vegetationVerts_, vegetationIndices_,
                           static_cast<float>(x) + ox * 0.36f, static_cast<float>(y) + oz * 0.36f,
                           base, biomass, f.fire[k], seed);
            }
        }
        vegetationTick_ = f.tick;
        vegetationRevision_ = f.stateRevision;
        vegetationDirty_ = false;
        if (vegetationVerts_.empty() || vegetationIndices_.empty()) return;
        vegetationVb_ = VertexBuffer::Builder().vertexCount(static_cast<uint32_t>(vegetationVerts_.size())).bufferCount(1)
            .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, 0, sizeof(TerrainVertex))
            .attribute(VertexAttribute::TANGENTS, 0, VertexBuffer::AttributeType::FLOAT4, 12, sizeof(TerrainVertex))
            .attribute(VertexAttribute::COLOR, 0, VertexBuffer::AttributeType::FLOAT4, 28, sizeof(TerrainVertex))
            .build(*engine_);
        vegetationIb_ = IndexBuffer::Builder().indexCount(static_cast<uint32_t>(vegetationIndices_.size())).bufferType(IndexBuffer::IndexType::UINT).build(*engine_);
        if (!vegetationVb_ || !vegetationIb_) { destroyVegetation(); return; }
        vegetationVb_->setBufferAt(*engine_, 0, ownedCopy(vegetationVerts_));
        vegetationIb_->setBuffer(*engine_, ownedCopy(vegetationIndices_));
        vegetation_ = utils::EntityManager::get().create();
        RenderableManager::Builder rb(1);
        rb.boundingBox({{0.0f, -10.0f, 0.0f}, {static_cast<float>(f.side), 18.0f, static_cast<float>(f.side)}})
          .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, vegetationVb_, vegetationIb_)
          .castShadows(true).receiveShadows(true);
        if (instance_) rb.material(0, instance_);
        rb.build(*engine_, vegetation_);
        scene_->addEntity(vegetation_);
    }

    static void appendEllipsoid(std::vector<TerrainVertex>& vertices, std::vector<uint32_t>& indices,
                                float3 center, float3 radius, float4 color, int rings = 4, int segments = 7) {
        const uint32_t first = static_cast<uint32_t>(vertices.size());
        for (int ring = 0; ring <= rings; ++ring) {
            const float latitude = -1.57079632679f + 3.14159265359f * static_cast<float>(ring) / static_cast<float>(rings);
            const float radial = girassol::dm::cos(latitude);
            const float vertical = girassol::dm::sin(latitude);
            for (int segment = 0; segment < segments; ++segment) {
                const float angle = 6.28318530718f * static_cast<float>(segment) / static_cast<float>(segments);
                appendVertex(vertices,
                    {center.x + girassol::dm::cos(angle) * radial * radius.x,
                     center.y + vertical * radius.y,
                     center.z + girassol::dm::sin(angle) * radial * radius.z}, color);
            }
        }
        for (int ring = 0; ring < rings; ++ring) {
            for (int segment = 0; segment < segments; ++segment) {
                const uint32_t a = first + static_cast<uint32_t>(ring * segments + segment);
                const uint32_t b = first + static_cast<uint32_t>(ring * segments + (segment + 1) % segments);
                const uint32_t c = a + static_cast<uint32_t>(segments);
                const uint32_t d = b + static_cast<uint32_t>(segments);
                indices.insert(indices.end(), {a, c, b, b, c, d});
            }
        }
    }

    static void appendAnimal(std::vector<TerrainVertex>& vertices, std::vector<uint32_t>& indices,
                             float x, float z, float ground, std::uint8_t kind, std::uint64_t seed) {
        const float tint = 0.88f + static_cast<float>((seed >> 10U) & 0xFFu) / 255.0f * 0.22f;
        const float3 brown{0.42f * tint, 0.25f * tint, 0.12f * tint};
        const float3 dark{0.12f * tint, 0.10f * tint, 0.08f * tint};
        const float3 green{0.20f * tint, 0.34f * tint, 0.13f * tint};
        const float3 blue{0.12f * tint, 0.32f * tint, 0.48f * tint};
        const float3 gold{0.68f * tint, 0.48f * tint, 0.12f * tint};
        const float yaw = static_cast<float>((seed >> 32U) & 0xFFFFu) / 65535.0f * 6.28318530718f;
        const float cs = girassol::dm::cos(yaw), sn = girassol::dm::sin(yaw);
        auto offset = [&](float dx, float dz) {
            return float3{x + dx * cs - dz * sn, ground, z + dx * sn + dz * cs};
        };
        if (kind == 0U) { // mamífero quadrúpede
            appendEllipsoid(vertices, indices, {x, ground + 0.24f, z}, {0.33f, 0.19f, 0.18f}, {brown, 1.0f});
            const auto head = offset(0.27f, 0.0f);
            appendEllipsoid(vertices, indices, {head.x, ground + 0.34f, head.z}, {0.13f, 0.13f, 0.12f}, {brown * 1.08f, 1.0f});
            for (int leg = 0; leg < 4; ++leg) {
                const float dx = leg < 2 ? -0.20f : 0.18f;
                const float dz = (leg % 2 == 0) ? -0.10f : 0.10f;
                const auto foot = offset(dx, dz);
                appendEllipsoid(vertices, indices, {foot.x, ground + 0.085f, foot.z},
                                {0.055f, 0.12f, 0.055f}, {dark, 1.0f}, 3, 6);
            }
        } else if (kind == 1U) { // ave
            appendEllipsoid(vertices, indices, {x, ground + 0.23f, z}, {0.22f, 0.15f, 0.15f}, {gold, 1.0f});
            const auto head = offset(0.18f, 0.0f);
            appendEllipsoid(vertices, indices, {head.x, ground + 0.34f, head.z}, {0.09f, 0.10f, 0.09f}, {gold, 1.0f}, 3, 6);
            const auto wingL = offset(-0.02f, -0.17f), wingR = offset(-0.02f, 0.17f);
            appendEllipsoid(vertices, indices, {wingL.x, ground + 0.25f, wingL.z}, {0.17f, 0.045f, 0.10f}, {dark, 1.0f}, 3, 6);
            appendEllipsoid(vertices, indices, {wingR.x, ground + 0.25f, wingR.z}, {0.17f, 0.045f, 0.10f}, {dark, 1.0f}, 3, 6);
        } else if (kind == 2U) { // réptil/anfíbio
            appendEllipsoid(vertices, indices, {x, ground + 0.105f, z}, {0.32f, 0.09f, 0.16f}, {green, 1.0f});
            const auto head = offset(0.28f, 0.0f);
            appendEllipsoid(vertices, indices, {head.x, ground + 0.13f, head.z}, {0.12f, 0.08f, 0.12f}, {green * 1.12f, 1.0f}, 3, 6);
        } else if (kind == 3U) { // peixe
            appendEllipsoid(vertices, indices, {x, ground + 0.22f, z}, {0.28f, 0.12f, 0.13f}, {blue, 1.0f});
            const auto tail = offset(-0.30f, 0.0f);
            appendEllipsoid(vertices, indices, {tail.x, ground + 0.22f, tail.z}, {0.12f, 0.035f, 0.12f}, {blue * 1.25f, 1.0f}, 3, 5);
        } else { // invertebrado
            appendEllipsoid(vertices, indices, {x, ground + 0.10f, z}, {0.18f, 0.09f, 0.10f}, {dark, 1.0f}, 3, 6);
            const auto wingL = offset(0.0f, -0.11f), wingR = offset(0.0f, 0.11f);
            appendEllipsoid(vertices, indices, {wingL.x, ground + 0.14f, wingL.z}, {0.12f, 0.025f, 0.075f}, {gold, 1.0f}, 3, 6);
            appendEllipsoid(vertices, indices, {wingR.x, ground + 0.14f, wingR.z}, {0.12f, 0.025f, 0.075f}, {gold, 1.0f}, 3, 6);
        }
    }

    void destroyWildlife() {
        if (!engine_) return;
        auto& em = utils::EntityManager::get();
        if (!wildlife_.isNull()) {
            scene_->remove(wildlife_);
            engine_->destroy(wildlife_);
            em.destroy(wildlife_);
            wildlife_ = {};
        }
        if (wildlifeVb_) { engine_->destroy(wildlifeVb_); wildlifeVb_ = nullptr; }
        if (wildlifeIb_) { engine_->destroy(wildlifeIb_); wildlifeIb_ = nullptr; }
    }

    void buildWildlife(const FrameData& f) {
        destroyWildlife();
        wildlifeVerts_.clear();
        wildlifeIndices_.clear();
        wildlifeTick_ = f.tick;
        wildlifeRevision_ = f.stateRevision;
        wildlifeDirty_ = false;
        const std::size_t cells = static_cast<std::size_t>(f.side) * static_cast<std::size_t>(f.side);
        if (f.faunaDensity.size() != cells || f.faunaKind.size() != cells) return;
        const std::size_t budget = static_cast<std::size_t>(std::clamp(plan_.particleBudget / 70, 24, 320));
        const int spacing = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(cells) / static_cast<double>(budget)))));
        const std::size_t estimate = std::min<std::size_t>(budget, cells / static_cast<std::size_t>(spacing * spacing) + 1);
        wildlifeVerts_.reserve(estimate * 210U);
        wildlifeIndices_.reserve(estimate * 900U);
        for (int y = spacing / 2; y < f.side; y += spacing) {
            for (int x = spacing / 2; x < f.side; x += spacing) {
                const std::size_t k = static_cast<std::size_t>(y) * static_cast<std::size_t>(f.side) + static_cast<std::size_t>(x);
                const float density = f.faunaDensity[k];
                if (!std::isfinite(density) || density < 0.35f || f.fire[k] > 0.7f) continue;
                const std::uint64_t seed = cellHash(x, y) ^ (static_cast<std::uint64_t>(f.faunaKind[k]) << 48U);
                const float ox = static_cast<float>((seed >> 9U) & 0xFFFFu) / 65535.0f - 0.5f;
                const float oz = static_cast<float>((seed >> 25U) & 0xFFFFu) / 65535.0f - 0.5f;
                const float ground = f.heights[k] * 0.004f + (f.faunaKind[k] == 3U ? 0.15f : 0.0f);
                appendAnimal(wildlifeVerts_, wildlifeIndices_, static_cast<float>(x) + ox * 0.40f,
                             static_cast<float>(y) + oz * 0.40f, ground, f.faunaKind[k], seed);
            }
        }
        if (wildlifeVerts_.empty() || wildlifeIndices_.empty()) return;
        wildlifeVb_ = VertexBuffer::Builder().vertexCount(static_cast<uint32_t>(wildlifeVerts_.size())).bufferCount(1)
            .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, 0, sizeof(TerrainVertex))
            .attribute(VertexAttribute::TANGENTS, 0, VertexBuffer::AttributeType::FLOAT4, 12, sizeof(TerrainVertex))
            .attribute(VertexAttribute::COLOR, 0, VertexBuffer::AttributeType::FLOAT4, 28, sizeof(TerrainVertex))
            .build(*engine_);
        wildlifeIb_ = IndexBuffer::Builder().indexCount(static_cast<uint32_t>(wildlifeIndices_.size())).bufferType(IndexBuffer::IndexType::UINT).build(*engine_);
        if (!wildlifeVb_ || !wildlifeIb_) { destroyWildlife(); return; }
        wildlifeVb_->setBufferAt(*engine_, 0, ownedCopy(wildlifeVerts_));
        wildlifeIb_->setBuffer(*engine_, ownedCopy(wildlifeIndices_));
        wildlife_ = utils::EntityManager::get().create();
        RenderableManager::Builder rb(1);
        rb.boundingBox({{0.0f, -10.0f, 0.0f}, {static_cast<float>(f.side), 6.0f, static_cast<float>(f.side)}})
          .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, wildlifeVb_, wildlifeIb_)
          .castShadows(true).receiveShadows(true);
        if (instance_) rb.material(0, instance_);
        rb.build(*engine_, wildlife_);
        scene_->addEntity(wildlife_);
    }

    void destroyWater() {
        if (!engine_) return;
        auto& em = utils::EntityManager::get();
        if (!waterMesh_.isNull()) {
            scene_->remove(waterMesh_);
            engine_->destroy(waterMesh_);
            em.destroy(waterMesh_);
            waterMesh_ = {};
        }
        if (waterVb_) { engine_->destroy(waterVb_); waterVb_ = nullptr; }
        if (waterIb_) { engine_->destroy(waterIb_); waterIb_ = nullptr; }
    }

    void buildWater(const FrameData& f) {
        destroyWater();
        waterVerts_.clear();
        waterIndices_.clear();
        const std::size_t cells = static_cast<std::size_t>(f.side) * static_cast<std::size_t>(f.side);
        if (f.water.size() != cells) return;
        const std::size_t budget = static_cast<std::size_t>(std::clamp(plan_.particleBudget / 5, 256, 4096));
        const int spacing = std::max(1, static_cast<int>(std::ceil(
            std::sqrt(static_cast<double>(cells) / static_cast<double>(budget)))));
        const float4 waterColor{0.035f, 0.16f, 0.29f, 0.94f};
        for (int y = spacing / 2; y < f.side; y += spacing) {
            for (int x = spacing / 2; x < f.side; x += spacing) {
                const std::size_t k = static_cast<std::size_t>(y) * static_cast<std::size_t>(f.side) + static_cast<std::size_t>(x);
                const float amount = f.water[k];
                if (!std::isfinite(amount) || amount <= 0.5f) continue;
                const float ground = f.heights[k] * 0.004f;
                const float surface = amount >= 9999.0f ? 0.0f : ground + std::min(amount * 0.0001f, 0.22f);
                const float x0 = static_cast<float>(x), z0 = static_cast<float>(y);
                const float x1 = std::min(static_cast<float>(f.side), x0 + 1.0f);
                const float z1 = std::min(static_cast<float>(f.side), z0 + 1.0f);
                const uint32_t first = static_cast<uint32_t>(waterVerts_.size());
                appendVertex(waterVerts_, {x0, surface + 0.004f, z0}, waterColor);
                appendVertex(waterVerts_, {x0, surface + 0.004f, z1}, waterColor);
                appendVertex(waterVerts_, {x1, surface + 0.004f, z0}, waterColor);
                appendVertex(waterVerts_, {x1, surface + 0.004f, z1}, waterColor);
                waterIndices_.insert(waterIndices_.end(), {first, first + 1U, first + 2U,
                                                           first + 2U, first + 1U, first + 3U});
            }
        }
        if (waterVerts_.empty() || waterIndices_.empty()) return;
        waterVb_ = VertexBuffer::Builder().vertexCount(static_cast<uint32_t>(waterVerts_.size())).bufferCount(1)
            .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, 0, sizeof(TerrainVertex))
            .attribute(VertexAttribute::TANGENTS, 0, VertexBuffer::AttributeType::FLOAT4, 12, sizeof(TerrainVertex))
            .attribute(VertexAttribute::COLOR, 0, VertexBuffer::AttributeType::FLOAT4, 28, sizeof(TerrainVertex))
            .build(*engine_);
        waterIb_ = IndexBuffer::Builder().indexCount(static_cast<uint32_t>(waterIndices_.size())).bufferType(IndexBuffer::IndexType::UINT).build(*engine_);
        if (!waterVb_ || !waterIb_) { destroyWater(); return; }
        waterVb_->setBufferAt(*engine_, 0, ownedCopy(waterVerts_));
        waterIb_->setBuffer(*engine_, ownedCopy(waterIndices_));
        waterMesh_ = utils::EntityManager::get().create();
        RenderableManager::Builder rb(1);
        rb.boundingBox({{0.0f, -2.0f, 0.0f}, {static_cast<float>(f.side), 20.0f, static_cast<float>(f.side)}})
          .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, waterVb_, waterIb_)
          .castShadows(false).receiveShadows(false);
        if (instance_) rb.material(0, instance_);
        rb.build(*engine_, waterMesh_);
        scene_->addEntity(waterMesh_);
    }

    static void appendQuad(std::vector<TerrainVertex>& vertices, std::vector<uint32_t>& indices,
                           float3 a, float3 b, float3 c, float3 d, float4 color) {
        const uint32_t first = static_cast<uint32_t>(vertices.size());
        appendVertex(vertices, a, color); appendVertex(vertices, b, color);
        appendVertex(vertices, c, color); appendVertex(vertices, d, color);
        indices.insert(indices.end(), {first, first + 1U, first + 2U, first + 2U, first + 1U, first + 3U});
    }

    static void appendOca(std::vector<TerrainVertex>& vertices, std::vector<uint32_t>& indices,
                          float x, float z, float ground) {
        constexpr int sides = 8;
        const float4 wall{0.42f, 0.26f, 0.12f, 1.0f};
        const float4 thatch{0.48f, 0.34f, 0.13f, 1.0f};
        const uint32_t base = static_cast<uint32_t>(vertices.size());
        for (int ring = 0; ring < 2; ++ring) {
            const float y = ground + (ring == 0 ? 0.0f : 0.52f);
            const float radius = ring == 0 ? 0.36f : 0.31f;
            for (int side = 0; side < sides; ++side) {
                const float angle = 6.28318530718f * static_cast<float>(side) / static_cast<float>(sides);
                appendVertex(vertices, {x + girassol::dm::cos(angle) * radius, y, z + girassol::dm::sin(angle) * radius}, wall);
            }
        }
        for (int side = 0; side < sides; ++side) {
            const uint32_t a = base + static_cast<uint32_t>(side);
            const uint32_t b = base + static_cast<uint32_t>((side + 1) % sides);
            const uint32_t c = base + static_cast<uint32_t>(sides + side);
            const uint32_t d = base + static_cast<uint32_t>(sides + (side + 1) % sides);
            indices.insert(indices.end(), {a, c, b, b, c, d});
        }
        const uint32_t apex = static_cast<uint32_t>(vertices.size());
        appendVertex(vertices, {x, ground + 1.18f, z}, thatch);
        for (int side = 0; side < sides; ++side) {
            const uint32_t a = base + static_cast<uint32_t>(sides + side);
            const uint32_t b = base + static_cast<uint32_t>(sides + (side + 1) % sides);
            indices.insert(indices.end(), {a, apex, b});
        }
    }

    static void appendCasa(std::vector<TerrainVertex>& vertices, std::vector<uint32_t>& indices,
                           float x, float z, float ground) {
        const float x0 = x + 0.18f, x1 = x + 0.82f;
        const float z0 = z + 0.18f, z1 = z + 0.82f;
        const float eave = ground + 0.62f, ridge = ground + 1.02f;
        const float4 wall{0.54f, 0.34f, 0.19f, 1.0f};
        const float4 roof{0.30f, 0.12f, 0.075f, 1.0f};
        appendQuad(vertices, indices, {x0, ground, z0}, {x0, ground, z1},
                   {x1, ground, z0}, {x1, ground, z1}, wall);
        appendQuad(vertices, indices, {x0, ground, z0}, {x1, ground, z0},
                   {x0, eave, z0}, {x1, eave, z0}, wall);
        appendQuad(vertices, indices, {x1, ground, z1}, {x0, ground, z1},
                   {x1, eave, z1}, {x0, eave, z1}, wall);
        appendQuad(vertices, indices, {x0, ground, z1}, {x0, ground, z0},
                   {x0, eave, z1}, {x0, eave, z0}, wall);
        appendQuad(vertices, indices, {x1, ground, z0}, {x1, ground, z1},
                   {x1, eave, z0}, {x1, eave, z1}, wall);
        // Telhado de duas águas: duas superfícies inclinadas e frontões triangulares.
        const float xm = (x0 + x1) * 0.5f;
        appendQuad(vertices, indices, {x0, eave, z0}, {x0, eave, z1},
                   {xm, ridge, z0}, {xm, ridge, z1}, roof);
        appendQuad(vertices, indices, {xm, ridge, z0}, {xm, ridge, z1},
                   {x1, eave, z0}, {x1, eave, z1}, roof);
        const uint32_t front = static_cast<uint32_t>(vertices.size());
        appendVertex(vertices, {x0, eave, z0}, wall);
        appendVertex(vertices, {x1, eave, z0}, wall);
        appendVertex(vertices, {xm, ridge, z0}, wall);
        indices.insert(indices.end(), {front, front + 1U, front + 2U});
        const uint32_t back = static_cast<uint32_t>(vertices.size());
        appendVertex(vertices, {x1, eave, z1}, wall);
        appendVertex(vertices, {x0, eave, z1}, wall);
        appendVertex(vertices, {xm, ridge, z1}, wall);
        indices.insert(indices.end(), {back, back + 1U, back + 2U});
    }

    void destroyStructures() {
        if (!engine_) return;
        auto& em = utils::EntityManager::get();
        if (!structuresMesh_.isNull()) {
            scene_->remove(structuresMesh_);
            engine_->destroy(structuresMesh_);
            em.destroy(structuresMesh_);
            structuresMesh_ = {};
        }
        if (structuresVb_) { engine_->destroy(structuresVb_); structuresVb_ = nullptr; }
        if (structuresIb_) { engine_->destroy(structuresIb_); structuresIb_ = nullptr; }
    }

    void buildStructures(const FrameData& f) {
        destroyStructures();
        structuresVerts_.clear();
        structuresIndices_.clear();
        const std::size_t cells = static_cast<std::size_t>(f.side) * static_cast<std::size_t>(f.side);
        if (f.structureKind.size() != cells) return;
        const std::size_t structureBudget = static_cast<std::size_t>(std::clamp(plan_.particleBudget / 20, 16, 512));
        std::size_t built = 0;
        for (int y = 0; y < f.side && built < structureBudget; ++y) {
            for (int x = 0; x < f.side && built < structureBudget; ++x) {
                const std::size_t k = static_cast<std::size_t>(y) * static_cast<std::size_t>(f.side) + static_cast<std::size_t>(x);
                if (f.structureKind[k] == 0U) continue;
                ++built;
                const float ground = f.heights[k] * 0.004f;
                if (f.structureKind[k] == 1U) appendOca(structuresVerts_, structuresIndices_, static_cast<float>(x), static_cast<float>(y), ground);
                else if (f.structureKind[k] == 2U) appendCasa(structuresVerts_, structuresIndices_, static_cast<float>(x), static_cast<float>(y), ground);
            }
        }
        if (structuresVerts_.empty() || structuresIndices_.empty()) return;
        structuresVb_ = VertexBuffer::Builder().vertexCount(static_cast<uint32_t>(structuresVerts_.size())).bufferCount(1)
            .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, 0, sizeof(TerrainVertex))
            .attribute(VertexAttribute::TANGENTS, 0, VertexBuffer::AttributeType::FLOAT4, 12, sizeof(TerrainVertex))
            .attribute(VertexAttribute::COLOR, 0, VertexBuffer::AttributeType::FLOAT4, 28, sizeof(TerrainVertex))
            .build(*engine_);
        structuresIb_ = IndexBuffer::Builder().indexCount(static_cast<uint32_t>(structuresIndices_.size())).bufferType(IndexBuffer::IndexType::UINT).build(*engine_);
        if (!structuresVb_ || !structuresIb_) { destroyStructures(); return; }
        structuresVb_->setBufferAt(*engine_, 0, ownedCopy(structuresVerts_));
        structuresIb_->setBuffer(*engine_, ownedCopy(structuresIndices_));
        structuresMesh_ = utils::EntityManager::get().create();
        RenderableManager::Builder rb(1);
        rb.boundingBox({{0.0f, -10.0f, 0.0f}, {static_cast<float>(f.side), 20.0f, static_cast<float>(f.side)}})
          .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, structuresVb_, structuresIb_)
          .castShadows(true).receiveShadows(true);
        if (instance_) rb.material(0, instance_);
        rb.build(*engine_, structuresMesh_);
        scene_->addEntity(structuresMesh_);
    }
    void buildTerrain(const FrameData& f) {
        if (!terrain_.isNull()) { scene_->remove(terrain_); engine_->destroy(terrain_); utils::EntityManager::get().destroy(terrain_); terrain_ = {}; }
        if (vb_) { engine_->destroy(vb_); vb_ = nullptr; }
        if (ib_) { engine_->destroy(ib_); ib_ = nullptr; }
        const int n = f.side; meshSide_ = n; terrainDataTick_ = f.tick; terrainRevision_ = f.stateRevision;
        const auto un = static_cast<std::size_t>(n);
        verts_.resize(un * un);
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const std::size_t k = static_cast<std::size_t>(y) * un + static_cast<std::size_t>(x);
                verts_[k].pos = {static_cast<float>(x), f.heights[k] * 0.004f, static_cast<float>(y)};
                verts_[k].tangents = {0, 0, 0, 1};
                verts_[k].color = colorFor(f, k);
            }
        std::vector<uint32_t> idx;
        idx.reserve((un - 1) * (un - 1) * 6);
        for (int y = 0; y + 1 < n; ++y)
            for (int x = 0; x + 1 < n; ++x) {
                const uint32_t a = static_cast<uint32_t>(y * n + x), b = a + 1, c = a + static_cast<uint32_t>(n), d = c + 1;
                idx.insert(idx.end(), {a, c, b, b, c, d});
            }
        indices_ = std::move(idx);
        vb_ = VertexBuffer::Builder().vertexCount(static_cast<uint32_t>(verts_.size())).bufferCount(1)
                  .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, 0, sizeof(TerrainVertex))
                  .attribute(VertexAttribute::TANGENTS, 0, VertexBuffer::AttributeType::FLOAT4, 12, sizeof(TerrainVertex))
                  .attribute(VertexAttribute::COLOR, 0, VertexBuffer::AttributeType::FLOAT4, 28, sizeof(TerrainVertex))
                  .build(*engine_);
        vb_->setBufferAt(*engine_, 0, ownedCopy(verts_));
        ib_ = IndexBuffer::Builder().indexCount(static_cast<uint32_t>(indices_.size())).bufferType(IndexBuffer::IndexType::UINT).build(*engine_);
        ib_->setBuffer(*engine_, ownedCopy(indices_));
        terrain_ = utils::EntityManager::get().create();
        RenderableManager::Builder rb(1);
        rb.boundingBox({{0, -10, 0}, {static_cast<float>(n), 50, static_cast<float>(n)}})
          .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, vb_, ib_)
          .castShadows(true).receiveShadows(true);
        if (instance_) rb.material(0, instance_);
        rb.build(*engine_, terrain_);
        scene_->addEntity(terrain_);
    }
    void updateColors(const FrameData& f) {
        for (std::size_t k = 0; k < verts_.size(); ++k) verts_[k].color = colorFor(f, k);
        vb_->setBufferAt(*engine_, 0, ownedCopy(verts_));
        terrainDataTick_ = f.tick;
        terrainRevision_ = f.stateRevision;
    }

    Engine* engine_ = nullptr; SwapChain* swap_ = nullptr; Renderer* renderer_ = nullptr; Scene* scene_ = nullptr; View* view_ = nullptr;
    Camera* camera_ = nullptr; utils::Entity cameraEntity_{}, sun_{}, terrain_{}, vegetation_{}, wildlife_{}, waterMesh_{}, structuresMesh_{}; Skybox* skybox_ = nullptr;
    Material* material_ = nullptr; MaterialInstance* instance_ = nullptr; ColorGrading* grading_ = nullptr;
    VertexBuffer* vb_ = nullptr; IndexBuffer* ib_ = nullptr;
    VertexBuffer* vegetationVb_ = nullptr; IndexBuffer* vegetationIb_ = nullptr;
    VertexBuffer* wildlifeVb_ = nullptr; IndexBuffer* wildlifeIb_ = nullptr;
    VertexBuffer* waterVb_ = nullptr; IndexBuffer* waterIb_ = nullptr;
    VertexBuffer* structuresVb_ = nullptr; IndexBuffer* structuresIb_ = nullptr;
    std::vector<TerrainVertex> verts_; std::vector<uint32_t> indices_;
    std::vector<TerrainVertex> vegetationVerts_; std::vector<uint32_t> vegetationIndices_;
    std::vector<TerrainVertex> wildlifeVerts_; std::vector<uint32_t> wildlifeIndices_;
    std::vector<TerrainVertex> waterVerts_; std::vector<uint32_t> waterIndices_;
    std::vector<TerrainVertex> structuresVerts_; std::vector<uint32_t> structuresIndices_;
    std::string materialDir_;
    bool headless_ = false, vegetationDirty_ = true, wildlifeDirty_ = true, environmentDirty_ = true;
    std::int64_t terrainDataTick_ = -1, vegetationTick_ = -1, wildlifeTick_ = -1, environmentTick_ = -1;
    std::uint64_t terrainRevision_ = 0, vegetationRevision_ = 0, wildlifeRevision_ = 0, environmentRevision_ = 0;
    int meshSide_ = 0, width_ = 0, height_ = 0; GraphicsPlan plan_; std::uint64_t frames_ = 0;
};
} // namespace

std::unique_ptr<IRenderBackend> createRenderBackend() { return std::make_unique<FilamentBackend>(); }
bool filamentAvailable() noexcept { return true; }

} // namespace girassol::gfx
#endif
