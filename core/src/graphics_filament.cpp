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
#include <filament/IndirectLight.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include "girassol/proctex.hpp"
#include "graphics_continental.hpp"
#include <backend/PixelBufferDescriptor.h>
#include <geometry/SurfaceOrientation.h>
#include <math/quat.h>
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
#include <math/half.h>
#include <math/vec3.h>
#include <utils/EntityManager.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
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

struct TerrainVertex { float3 pos; float4 tangents; float4 color; float3 normal{0.0f, 1.0f, 0.0f}; };

/// Calcula normais suaves (média ponderada por área) a partir dos triângulos e as converte no quaternion de
/// referencial tangente que o Filament espera em VertexAttribute::TANGENTS. Sem isto o quaternion é {0,0,0,1}
/// (normal inválida) e toda a iluminação sai errada.
void finishMesh(std::vector<TerrainVertex>& v, const std::vector<std::uint32_t>& idx) {
    if (v.empty()) return;
    for (auto& x : v) x.normal = {0.0f, 0.0f, 0.0f};
    for (std::size_t i = 0; i + 2 < idx.size(); i += 3) {
        TerrainVertex& a = v[idx[i]]; TerrainVertex& b = v[idx[i + 1]]; TerrainVertex& c = v[idx[i + 2]];
        const float3 n = cross(b.pos - a.pos, c.pos - a.pos);   // comprimento = 2·área
        a.normal += n; b.normal += n; c.normal += n;
    }
    std::vector<float3> normals(v.size());
    for (std::size_t i = 0; i < v.size(); ++i) {
        const float l = length(v[i].normal);
        normals[i] = l > 1e-12f ? v[i].normal / l : float3{0.0f, 1.0f, 0.0f};
        v[i].normal = normals[i];
    }
    std::vector<quatf> q(v.size());
    geometry::SurfaceOrientation* so = geometry::SurfaceOrientation::Builder().vertexCount(v.size()).normals(normals.data()).build();
    so->getQuats(q.data(), q.size());
    delete so;
    for (std::size_t i = 0; i < v.size(); ++i) v[i].tangents = {q[i].x, q[i].y, q[i].z, q[i].w};
}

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
        const char* envBackend = std::getenv("GIRASSOL_GFX_BACKEND");
        const std::string eb = envBackend ? envBackend : "";
        // Host: sem janela e sem pedido explícito de GPU ⇒ NOOP (CI). Com GIRASSOL_GFX_BACKEND=vulkan|gles, renderiza de
        // verdade em uma swapchain headless (ex.: Vulkan por software/lavapipe), o que permite capturar imagens reais.
        const bool realHeadless = headless_ && (eb == "vulkan" || eb == "gles" || eb == "opengl");
        realHeadless_ = realHeadless;
        if (headless_ && !realHeadless) {
            engine_ = Engine::create(Engine::Backend::NOOP);
        } else if (realHeadless) {
            engine_ = Engine::create(eb == "vulkan" ? Engine::Backend::VULKAN : Engine::Backend::OPENGL);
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
        swap_ = headless_ ? engine_->createSwapChain(static_cast<uint32_t>(width), static_cast<uint32_t>(height), realHeadless ? SwapChain::CONFIG_READABLE : 0)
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
        // Céu e IBL são gerados em updateSky() no primeiro quadro (dependem da hora e das nuvens do mundo).
        sun_ = utils::EntityManager::get().create();
        LightManager::ShadowOptions sh; sh.mapSize = static_cast<uint32_t>(std::clamp(plan_.shadowMapSize, 512, 2048)); sh.stable = true;
        sh.shadowCascades = 3; sh.shadowFar = 1200.0f; sh.stable = true; sh.lispsm = true;
        LightManager::Builder(LightManager::Type::SUN).color({1.0f, 0.96f, 0.88f}).intensity(110000.0f).sunAngularRadius(0.54f).sunHaloSize(2.0f).sunHaloFalloff(80.0f)
            .direction({0.3f, -1.0f, -0.4f}).castShadows(true).shadowOptions(sh).build(*engine_, sun_);
        scene_->addEntity(sun_);
        camera_->setExposure(16.0f, 1.0f / 125.0f, 200.0f);
        if (!materialDir_.empty()) {
            const auto blob = readAll(materialDir_ + "/terrain.filamat");
            if (!blob.empty()) {
                material_ = Material::Builder().package(blob.data(), blob.size()).build(*engine_);
                if (material_) {
                    instance_ = material_->createInstance();
                    instance_->setParameter("wetness", 0.0f);
                    instance_->setParameter("grain", 1.0f);
                    instance_->setParameter("snowY", 1.0e9f);
                    instance_->setParameter("mode", 1.0f);
                    propInstance_ = material_->createInstance();
                    propInstance_->setParameter("wetness", 0.0f);
                    propInstance_->setParameter("grain", 1.0f);
                    propInstance_->setParameter("snowY", 1.0e9f);
                    propInstance_->setParameter("mode", 0.0f);
                    bindProceduralTextures();
                }
            }
            const auto wblob = readAll(materialDir_ + "/water.filamat");
            if (!wblob.empty()) {
                waterMaterial_ = Material::Builder().package(wblob.data(), wblob.size()).build(*engine_);
                if (waterMaterial_) {
                    waterInstance_ = waterMaterial_->createInstance();
                    waterInstance_->setParameter("time", 0.0f);
                    waterInstance_->setParameter("deepColor", float3{0.02f, 0.10f, 0.16f});
                }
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
        // o governador adaptativo pode trocar o plano no meio do mundo continental: as opções da View abaixo são as da
        // ilha (AO de 0,35 m, resolução dinâmica, sombras) — o perfil continental é reaplicado no próximo quadro dele
        contTier_ = nullptr;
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
        View::BloomOptions bloom; bloom.enabled = p.bloom > 0.01; bloom.strength = static_cast<float>(0.06 * p.bloom); bloom.threshold = true; bloom.highlight = 120.0f;
        if (dbg() & 16) bloom.enabled = false;
        view_->setBloomOptions(bloom);
        View::MultiSampleAntiAliasingOptions msaa; msaa.enabled = p.msaa > 1; msaa.sampleCount = static_cast<uint8_t>(std::clamp(p.msaa, 1, 8));
        view_->setMultiSampleAntiAliasingOptions(msaa);
        View::TemporalAntiAliasingOptions taa; taa.enabled = p.upscaler == Upscaler::GsrTemporal;
        view_->setTemporalAntiAliasingOptions(taa);
        View::VignetteOptions vig; vig.enabled = true; vig.midPoint = 0.78f; vig.feather = 0.5f;
        if (dbg() & 32) vig.enabled = false;
        view_->setVignetteOptions(vig);
        view_->setShadowingEnabled(p.shadowMapSize >= 512);
        View::AmbientOcclusionOptions ao; ao.enabled = p.shadowMapSize >= 1024; ao.radius = 0.35f; ao.intensity = 1.1f; ao.quality = QualityLevel::LOW;
        view_->setAmbientOcclusionOptions(ao);
        view_->setShadowType(p.shadowMapSize >= 1024 ? View::ShadowType::PCF : View::ShadowType::PCF);
        if (!grading_) {
            // Curva fílmica (base da emulação Kodak 2383 / Dehancer; grão e halação ficam no pós AGSL do Compose)
            FilmicToneMapper filmic;
            grading_ = ColorGrading::Builder().toneMapper(&filmic).contrast(1.12f).saturation(0.95f).build(*engine_);
            view_->setColorGrading(grading_);
        }
    }

    bool render(const FrameData& f) override {
        if (!engine_) return false;
        if (f.continental) return renderContinental(f);
        if (f.side <= 1) return false;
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
        const SunState sun = frameSun(f);
        updateSky(f, sun);
        updateAtmosphere(f, sun);
        const float tsec = std::chrono::duration<float>(std::chrono::steady_clock::now() - t0_).count();
        if (waterInstance_) waterInstance_->setParameter("time", tsec);
        if (instance_ && rockA_) instance_->setParameter("timeSec", tsec);
        if (instance_) { instance_->setParameter("wetness", std::clamp(f.precipitation / 5.0f, 0.0f, 1.0f)); instance_->setParameter("snowY", f.snowLine * 0.004f); }
        camera_->lookAt({f.cameraX, f.cameraZ, f.cameraY}, {f.targetX, f.targetZ, f.targetY}, {0, 1, 0});
        if (renderer_->beginFrame(swap_)) {
            renderer_->render(view_);
            if (wantCapture_ && realHeadless_) {
                capturePixels_.assign(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_) * 4U, 0U);
                captureW_ = width_; captureH_ = height_; captureDone_ = false;
                backend::PixelBufferDescriptor pb(capturePixels_.data(), capturePixels_.size(), backend::PixelDataFormat::RGBA, backend::PixelDataType::UBYTE,
                    [](void*, size_t, void* user) { *static_cast<bool*>(user) = true; }, &captureDone_);
                renderer_->readPixels(0, 0, static_cast<uint32_t>(width_), static_cast<uint32_t>(height_), std::move(pb));
            }
            renderer_->endFrame();
            ++frames_;
            return true;
        }
        return false;
    }

    void detach() override {
        if (!engine_) return;
        cont_.reset();
        auto& em = utils::EntityManager::get();
        if (!terrain_.isNull()) { scene_->remove(terrain_); engine_->destroy(terrain_); em.destroy(terrain_); terrain_ = {}; }
        destroyVegetation();
        destroyWildlife();
        destroyWater();
        destroyStructures();
        if (vb_) engine_->destroy(vb_);
        if (ib_) engine_->destroy(ib_);
        if (propInstance_) { engine_->destroy(propInstance_); propInstance_ = nullptr; }
        if (instance_) engine_->destroy(instance_);
        if (material_) engine_->destroy(material_);
        destroyProceduralTextures();   // depois das instâncias que as referenciam
        if (grading_) engine_->destroy(grading_);
        if (!sun_.isNull()) { engine_->destroy(sun_); em.destroy(sun_); sun_ = {}; }
        destroySky();
        if (waterInstance_) { engine_->destroy(waterInstance_); waterInstance_ = nullptr; }
        if (waterMaterial_) { engine_->destroy(waterMaterial_); waterMaterial_ = nullptr; }
        if (!cameraEntity_.isNull()) { engine_->destroyCameraComponent(cameraEntity_); em.destroy(cameraEntity_); cameraEntity_ = {}; }
        if (view_) engine_->destroy(view_);
        if (scene_) engine_->destroy(scene_);
        if (renderer_) engine_->destroy(renderer_);
        if (swap_) engine_->destroy(swap_);
        Engine::destroy(&engine_);
        engine_ = nullptr; swap_ = nullptr; renderer_ = nullptr; scene_ = nullptr; view_ = nullptr; camera_ = nullptr;
        material_ = nullptr; instance_ = nullptr; grading_ = nullptr; vb_ = nullptr; ib_ = nullptr;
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

    ContinentalStats continentalStats() const override { return cont_ ? cont_->stats() : ContinentalStats{}; }

    /// Mundo continental (Japão): câmera relativa na origem, CDLOD, água, vegetação instanciada, nuvens volumétricas.
    bool renderContinental(const FrameData& f) {
        const ContinentalView& v = *f.continental;
        if (!cont_) {
            // a ilha pequena deixa de ser desenhada
            destroyVegetation(); destroyWildlife(); destroyWater(); destroyStructures();
            if (!terrain_.isNull()) { scene_->remove(terrain_); engine_->destroy(terrain_); utils::EntityManager::get().destroy(terrain_); terrain_ = {}; }
            cont_ = std::make_unique<ContinentalScene>(*engine_, *scene_, materialDir_);
            if (!cont_->ok()) { std::fprintf(stderr, "[gfx] cena continental: materiais ausentes em %s\n", materialDir_.c_str()); cont_.reset(); return false; }
            contTier_ = nullptr;
        }
        if (contTier_ != v.tier.name) { applyContinentalTier(v.tier); contTier_ = v.tier.name; }
        cont_->setViewport(width_, height_, 55.0);
        camera_->setProjection(55.0, static_cast<double>(std::max(1, width_)) / std::max(1, height_), 0.2, 600000.0, Camera::Fov::VERTICAL);
        const SunState sun = frameSun(f);
        updateSky(f, sun);
        updateAtmosphere(f, sun);
        {   // névoa em escala real: visibilidade ~60 km no ar limpo, cai com umidade e chuva; nível do mar relativo à câmera
            View::FogOptions fog;
            fog.enabled = true;
            const SkySample hz = skyHorizon(sun, f.cloudCover, f.humidity);
            fog.color = {hz.r, hz.g, hz.b};
            fog.density = static_cast<float>(1.4e-5 + 4.0e-5 * std::clamp(static_cast<double>(f.humidity), 0.0, 1.0) * 0.5 + 6.0e-5 * std::clamp(f.precipitation / 20.0, 0.0, 1.0));
            fog.distance = 250.0f;
            fog.height = static_cast<float>(-v.camZ);
            fog.heightFalloff = 1.0f / 1800.0f;
            fog.maximumOpacity = 0.92f;
            fog.cutOffDistance = 5.0e5f;
            if (dbg() & 1) fog.enabled = false;
            view_->setFogOptions(fog);
        }
        cont_->update(v, *camera_, sun, f.cloudCover, f.precipitation);
        // relâmpago: o céu inteiro clareia (IBL) além da luz direcional do clarão
        {   // de dia o reforço do céu é pequeno (o céu já é claro); à noite o clarão ilumina a paisagem inteira
            const float dark = 1.0f - 0.85f * std::clamp((sun.elevation + 0.05f) / 0.3f, 0.0f, 1.0f);
            if (ibl_) ibl_->setIntensity(30000.0f * (1.0f + 2.5f * dark * static_cast<float>(std::min(cont_->stats().lightning, 2.0))));
        }
        if (dbg() & 8) std::fprintf(stderr, "[gfx-cont] escala %.3f hora %.2f sol elev %.3f lux %.0f nuvem %.2f chuva %.1f raio %.3f camZ %.1f\n", static_cast<double>(view_->getLastDynamicResolutionScale().x), static_cast<double>(f.hour), static_cast<double>(sun.elevation), static_cast<double>(sun.lux), static_cast<double>(f.cloudCover), static_cast<double>(f.precipitation), cont_->stats().lightning, v.camZ);
        if (realHeadless_) engine_->flushAndWait();   // GPU por software (testes): espera o quadro anterior em vez de pular
        if (renderer_->beginFrame(swap_)) {
            renderer_->render(view_);
            if (wantCapture_ && realHeadless_) {
                capturePixels_.assign(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_) * 4U, 0U);
                captureW_ = width_; captureH_ = height_; captureDone_ = false;
                backend::PixelBufferDescriptor pb(capturePixels_.data(), capturePixels_.size(), backend::PixelDataFormat::RGBA, backend::PixelDataType::UBYTE,
                    [](void*, size_t, void* user) { *static_cast<bool*>(user) = true; }, &captureDone_);
                renderer_->readPixels(0, 0, static_cast<uint32_t>(width_), static_cast<uint32_t>(height_), std::move(pb));
            }
            renderer_->endFrame();
            ++frames_;
            return true;
        }
        if (dbg() & 8) std::fprintf(stderr, "[gfx] beginFrame recusou o quadro continental\n");
        return false;
    }

    void applyContinentalTier(const ContinentalTier& t) {
        // resolução dinâmica só sem SSR: com as duas, o SSR do Filament 1.81 lê o histórico do quadro anterior com a escala
        // errada quando ela muda (chão molhado com reflexos de outras partes da tela, até saturar em branco com o bloom)
        View::DynamicResolutionOptions dr; dr.enabled = t.dynResMin < 0.99f && !t.ssr; dr.minScale = {t.dynResMin, t.dynResMin}; dr.maxScale = {t.dynResMax, t.dynResMax};
        dr.quality = QualityLevel::MEDIUM;
        view_->setDynamicResolutionOptions(dr);
        View::ScreenSpaceReflectionsOptions ssr; ssr.enabled = t.ssr; ssr.maxDistance = 120.0f; ssr.thickness = 0.4f;
        view_->setScreenSpaceReflectionsOptions(ssr);
        // TAA (8/12 GB): resolve o serrilhado de grama, raminhos e cristas; com ele o FXAA fica desligado
        View::TemporalAntiAliasingOptions taa; taa.enabled = t.taa; taa.feedback = 0.12f; taa.filterWidth = 1.0f;
        view_->setTemporalAntiAliasingOptions(taa);
        view_->setAntiAliasing(t.taa ? View::AntiAliasing::NONE : View::AntiAliasing::FXAA);
        View::AmbientOcclusionOptions ao; ao.enabled = t.gtao || t.shadowMapSize >= 1024; ao.radius = 1.2f; ao.intensity = 1.0f;
        ao.aoType = t.gtao ? View::AmbientOcclusionOptions::AmbientOcclusionType::GTAO : View::AmbientOcclusionOptions::AmbientOcclusionType::SAO;
        ao.quality = t.gtao ? QualityLevel::MEDIUM : QualityLevel::LOW;
        view_->setAmbientOcclusionOptions(ao);
        view_->setShadowingEnabled(true);
        auto& lm = engine_->getLightManager();
        if (auto li = lm.getInstance(sun_); li.isValid()) {
            LightManager::ShadowOptions so = lm.getShadowOptions(li);
            so.mapSize = static_cast<uint32_t>(t.shadowMapSize);
            so.shadowCascades = static_cast<uint8_t>(std::clamp(t.shadowCascades, 1, 4));
            so.shadowFar = 900.0f;
            so.screenSpaceContactShadows = t.contactShadows;   // micro-sombras: pedras e tufos assentam no chão
            so.stepCount = 8; so.maxShadowDistance = 0.45f;
            lm.setShadowOptions(li, so);
        }
        // ACES (filme) no mundo continental
        if (grading_) engine_->destroy(grading_);
        ACESToneMapper aces;
        grading_ = ColorGrading::Builder().toneMapper(&aces).contrast(1.05f).saturation(1.02f).build(*engine_);
        view_->setColorGrading(grading_);
    }

    bool capture(const FrameData& f, std::vector<std::uint8_t>& rgba, int& w, int& h) override {
        if (!engine_ || !realHeadless_) return false;
        if (dbg() & 8) std::fprintf(stderr, "[gfx] hora %.1f dia %.1f lat %.1f nuvens %.2f chuva %.3f umid %.2f vento %.1f neve %.0f\n", static_cast<double>(f.hour), static_cast<double>(f.dayOfYear), static_cast<double>(f.latitudeDeg), static_cast<double>(f.cloudCover), static_cast<double>(f.precipitation), static_cast<double>(f.humidity), static_cast<double>(f.windMs), static_cast<double>(f.snowLine));
        wantCapture_ = true;
        const bool ok = render(f);
        wantCapture_ = false;
        if (!ok) return false;
        engine_->flushAndWait();
        if (!captureDone_) return false;
        w = captureW_; h = captureH_;
        rgba.assign(capturePixels_.size(), 0U);
        rgba = capturePixels_;   // no Vulkan a linha 0 já é o topo
        return true;
    }

private:
    static float4 colorFor(const FrameData& f, std::size_t k) {
        const float w = f.water[k], b = std::clamp(f.biomass[k] / 25.0f, 0.0f, 1.0f), fi = std::clamp(f.fire[k], 0.0f, 1.0f);
        const float j = 0.88f + 0.24f * static_cast<float>(cellHash(static_cast<int>(k % 4096u), static_cast<int>(k / 4096u)) & 0xFFu) / 255.0f;
        float3 c = (float3{0.36f, 0.30f, 0.22f} * (1 - b) + float3{0.13f, 0.30f, 0.10f} * b) * j;
        if (w > 0.5f) c = float3{0.06f, 0.14f, 0.20f} * j;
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
                           static_cast<float>(x) + ox * 0.9f, static_cast<float>(y) + oz * 0.9f,
                           base, biomass * (0.7f + 0.6f * static_cast<float>((seed >> 40) & 0xFFu) / 255.0f), f.fire[k], seed);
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
        finishMesh(vegetationVerts_, vegetationIndices_);
        vegetationVb_->setBufferAt(*engine_, 0, ownedCopy(vegetationVerts_));
        vegetationIb_->setBuffer(*engine_, ownedCopy(vegetationIndices_));
        vegetation_ = utils::EntityManager::get().create();
        RenderableManager::Builder rb(1);
        rb.boundingBox({{0.0f, -10.0f, 0.0f}, {static_cast<float>(f.side), 18.0f, static_cast<float>(f.side)}})
          .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, vegetationVb_, vegetationIb_)
          .castShadows(true).receiveShadows(true);
        if (propInstance_) rb.material(0, propInstance_);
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
        finishMesh(wildlifeVerts_, wildlifeIndices_);
        wildlifeVb_->setBufferAt(*engine_, 0, ownedCopy(wildlifeVerts_));
        wildlifeIb_->setBuffer(*engine_, ownedCopy(wildlifeIndices_));
        wildlife_ = utils::EntityManager::get().create();
        RenderableManager::Builder rb(1);
        rb.boundingBox({{0.0f, -10.0f, 0.0f}, {static_cast<float>(f.side), 6.0f, static_cast<float>(f.side)}})
          .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, wildlifeVb_, wildlifeIb_)
          .castShadows(true).receiveShadows(true);
        if (propInstance_) rb.material(0, propInstance_);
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
        const int spacing = 1;   // água contínua: uma face por célula (sem decimação, senão aparecem "ilhas" quadradas)
        const float4 waterColor{0.035f, 0.16f, 0.29f, 0.94f};
        for (int y = spacing / 2; y < f.side; y += spacing) {
            for (int x = spacing / 2; x < f.side; x += spacing) {
                const std::size_t k = static_cast<std::size_t>(y) * static_cast<std::size_t>(f.side) + static_cast<std::size_t>(x);
                const float amount = f.water[k];
                if (!std::isfinite(amount) || amount <= 0.5f || amount >= 9999.0f) continue;   // oceano: plano infinito abaixo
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
        {   // oceano até o horizonte: um quadrilátero gigante no nível do mar (a névoa o funde ao céu)
            const float R = 3000.0f, S = static_cast<float>(f.side), y0 = 0.004f - 0.002f;
            const uint32_t first = static_cast<uint32_t>(waterVerts_.size());
            appendVertex(waterVerts_, {-R, y0, -R}, waterColor);
            appendVertex(waterVerts_, {-R, y0, S + R}, waterColor);
            appendVertex(waterVerts_, {S + R, y0, -R}, waterColor);
            appendVertex(waterVerts_, {S + R, y0, S + R}, waterColor);
            waterIndices_.insert(waterIndices_.end(), {first, first + 1U, first + 2U, first + 2U, first + 1U, first + 3U});
        }
        if (waterVerts_.empty() || waterIndices_.empty()) return;
        waterVb_ = VertexBuffer::Builder().vertexCount(static_cast<uint32_t>(waterVerts_.size())).bufferCount(1)
            .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, 0, sizeof(TerrainVertex))
            .attribute(VertexAttribute::TANGENTS, 0, VertexBuffer::AttributeType::FLOAT4, 12, sizeof(TerrainVertex))
            .attribute(VertexAttribute::COLOR, 0, VertexBuffer::AttributeType::FLOAT4, 28, sizeof(TerrainVertex))
            .build(*engine_);
        waterIb_ = IndexBuffer::Builder().indexCount(static_cast<uint32_t>(waterIndices_.size())).bufferType(IndexBuffer::IndexType::UINT).build(*engine_);
        if (!waterVb_ || !waterIb_) { destroyWater(); return; }
        finishMesh(waterVerts_, waterIndices_);
        waterVb_->setBufferAt(*engine_, 0, ownedCopy(waterVerts_));
        waterIb_->setBuffer(*engine_, ownedCopy(waterIndices_));
        waterMesh_ = utils::EntityManager::get().create();
        RenderableManager::Builder rb(1);
        rb.boundingBox({{-3000.0f, -2.0f, -3000.0f}, {static_cast<float>(f.side) + 3000.0f, 20.0f, static_cast<float>(f.side) + 3000.0f}})
          .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, waterVb_, waterIb_)
          .castShadows(false).receiveShadows(false);
        if (waterInstance_) rb.material(0, waterInstance_); else if (instance_) rb.material(0, instance_);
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
        finishMesh(structuresVerts_, structuresIndices_);
        structuresVb_->setBufferAt(*engine_, 0, ownedCopy(structuresVerts_));
        structuresIb_->setBuffer(*engine_, ownedCopy(structuresIndices_));
        structuresMesh_ = utils::EntityManager::get().create();
        RenderableManager::Builder rb(1);
        rb.boundingBox({{0.0f, -10.0f, 0.0f}, {static_cast<float>(f.side), 20.0f, static_cast<float>(f.side)}})
          .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, structuresVb_, structuresIb_)
          .castShadows(true).receiveShadows(true);
        if (propInstance_) rb.material(0, propInstance_);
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
        finishMesh(verts_, indices_);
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

    // ───────────── Céu, IBL, névoa, sol (realismo) ─────────────
    /// Cubemap RGB float → Texture RGBA16F com cadeia de mips calculada na CPU (média 2×2). Evita generateMipmaps,
    /// que exige formato renderável (R11F_G11F_B10F não é renderável no OpenGL ES 3.0 sem extensões).
    template <int N> static Texture* makeCube(Engine& e, int size, int levels, const std::vector<float>& rgb) {
        // RGBA16F com dados half já convertidos na CPU: o upload é cópia direta. (RGB float → R11F_G11F_B10F obrigava o
        // backend a converter o formato no upload; dependendo da ordem de alocação dos buffers de staging o cubemap
        // chegava corrompido e o IBL saturava a cena inteira em branco — reproduzido no Vulkan.)
        Texture* t = Texture::Builder().width(static_cast<uint32_t>(size)).height(static_cast<uint32_t>(size)).levels(static_cast<uint8_t>(levels))
                         .format(Texture::InternalFormat::RGBA16F).sampler(Texture::Sampler::SAMPLER_CUBEMAP).usage(Texture::Usage::DEFAULT).build(e);
        if (!t) return nullptr;
        std::vector<float> cur = rgb;
        int sz = size;
        for (int level = 0; level < levels; ++level) {
            auto* heap = new std::vector<math::half>(cur.size() / 3U * 4U);
            for (std::size_t k = 0, n = cur.size() / 3U; k < n; ++k) {
                (*heap)[k * 4 + 0] = math::half(std::min(cur[k * 3 + 0], 60000.0f)); (*heap)[k * 4 + 1] = math::half(std::min(cur[k * 3 + 1], 60000.0f));
                (*heap)[k * 4 + 2] = math::half(std::min(cur[k * 3 + 2], 60000.0f)); (*heap)[k * 4 + 3] = math::half(1.0f);
            }
            Texture::PixelBufferDescriptor pb(heap->data(), heap->size() * sizeof(math::half), Texture::Format::RGBA, Texture::Type::HALF,
                [](void*, size_t, void* user) { delete static_cast<std::vector<math::half>*>(user); }, heap);
            t->setImage(e, static_cast<size_t>(level), 0, 0, 0, static_cast<uint32_t>(sz), static_cast<uint32_t>(sz), 6, std::move(pb));
            if (level + 1 >= levels || sz <= 1) break;
            const int ns = sz / 2;
            std::vector<float> next(static_cast<std::size_t>(6) * static_cast<std::size_t>(ns) * static_cast<std::size_t>(ns) * 3U);
            for (int face = 0; face < 6; ++face)
                for (int y = 0; y < ns; ++y)
                    for (int x = 0; x < ns; ++x)
                        for (int c = 0; c < 3; ++c) {
                            auto at = [&](int xx, int yy) { return cur[((static_cast<std::size_t>(face) * static_cast<std::size_t>(sz) + static_cast<std::size_t>(yy)) * static_cast<std::size_t>(sz) + static_cast<std::size_t>(xx)) * 3U + static_cast<std::size_t>(c)]; };
                            next[((static_cast<std::size_t>(face) * static_cast<std::size_t>(ns) + static_cast<std::size_t>(y)) * static_cast<std::size_t>(ns) + static_cast<std::size_t>(x)) * 3U + static_cast<std::size_t>(c)] =
                                0.25f * (at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1));
                        }
            cur.swap(next); sz = ns;
        }
        return t;
    }
    static int dbg() { static const int v = [] { const char* e = std::getenv("GIRASSOL_GFX_DEBUG"); return e ? std::atoi(e) : 0; }(); return v; }
    void destroySky() {
        if (!engine_) return;
        if (ibl_) { scene_->setIndirectLight(nullptr); engine_->destroy(ibl_); ibl_ = nullptr; }
        if (skybox_) { scene_->setSkybox(nullptr); engine_->destroy(skybox_); skybox_ = nullptr; }
        if (skyTex_) { engine_->destroy(skyTex_); skyTex_ = nullptr; }
        if (irrTex_) { engine_->destroy(irrTex_); irrTex_ = nullptr; }
        skyKeyHour_ = -100.0f;
    }
    /// Reconstrói céu/IBL quando a hora (≥ 0,2 h) ou a cobertura de nuvens (≥ 0,08) mudam o suficiente.
    /// Sol/Lua: efemérides reais quando o motor fornece o instante (dia juliano); senão o modelo simples por hora.
    static SunState frameSun(const FrameData& f) {
        if (f.julianDay > 0.0) return sunMoonLight(f.julianDay, f.latitudeDeg, f.longitudeDeg, f.cloudCover, f.mirrorNS);
        return sunForHour(f.hour, f.dayOfYear, f.latitudeDeg, f.cloudCover);
    }
    void updateSky(const FrameData& f, const SunState& sun) {
        if (!engine_ || !scene_) return;
        if (std::fabs(f.hour - skyKeyHour_) < 0.2f && std::fabs(f.cloudCover - skyKeyCloud_) < 0.08f && skybox_) return;
        skyKeyHour_ = f.hour; skyKeyCloud_ = f.cloudCover;
        Skybox* oldSky = skybox_; IndirectLight* oldIbl = ibl_; Texture* oldTex = skyTex_; Texture* oldIrr = irrTex_;
        const int sz = 128;   // 128² por face: estrelas e disco solar nítidos
        // noite: Via Láctea e Nuvens de Magalhães no cubemap; estrelas como sprites no mundo continental (no mundo-ilha,
        // espalhadas no próprio cubemap)
        SkyAstro night;
        const bool isNight = sun.ephemeris && sun.elevation < -0.03f;
        if (isNight) { night = buildSkyAstro(f.julianDay, f.latitudeDeg, f.longitudeDeg, f.mirrorNS); night.splatPoints = (cont_ == nullptr); }
        skyTex_ = makeCube<0>(*engine_, sz, 7, skyCubemap(sz, sun, f.cloudCover, f.humidity, false, isNight ? &night : nullptr));
        if (cont_) cont_->setStars(isNight ? &night : nullptr, f.cloudCover);
        irrTex_ = makeCube<0>(*engine_, 16, 1, skyCubemap(16, sun, f.cloudCover, f.humidity, true));
        if (skyTex_) skybox_ = Skybox::Builder().environment(skyTex_).intensity(30000.0f).build(*engine_);
        if (skyTex_ && irrTex_) ibl_ = IndirectLight::Builder().reflections(skyTex_).irradiance(irrTex_).intensity(30000.0f).build(*engine_);
        scene_->setSkybox(skybox_);
        scene_->setIndirectLight((dbg() & 2) ? nullptr : ibl_);
        if (oldSky) engine_->destroy(oldSky);
        if (oldIbl) engine_->destroy(oldIbl);
        if (oldTex) engine_->destroy(oldTex);
        if (oldIrr) engine_->destroy(oldIrr);
    }
    void updateAtmosphere(const FrameData& f, const SunState& sun) {
        // sol/lua: direção, cor e intensidade pela hora; nuvens atenuam
        auto& lm = engine_->getLightManager();
        if (auto li = lm.getInstance(sun_); li.isValid()) {
            lm.setDirection(li, normalize(float3{-sun.dir.x, -sun.dir.y, -sun.dir.z}));
            lm.setColor(li, {sun.r, sun.g, sun.b});
            lm.setIntensity(li, (dbg() & 4) ? 1.0f : std::max(sun.lux, 1.0f));
        }
        // névoa de perspectiva aérea: cor do horizonte; densidade cresce com umidade, chuva e nuvens
        const SkySample hz = skyHorizon(sun, f.cloudCover, f.humidity);
        View::FogOptions fog;
        fog.enabled = plan_.viewDistanceCells >= 8;
        fog.color = {hz.r, hz.g, hz.b};
        fog.density = 0.0009f + 0.0016f * std::clamp(f.humidity, 0.0f, 1.0f) + 0.004f * std::clamp(f.precipitation / 10.0f, 0.0f, 1.0f);
        fog.distance = 20.0f;
        fog.height = -2.0f; fog.heightFalloff = 0.12f;
        fog.maximumOpacity = 0.9f;
        fog.cutOffDistance = 1.0e6f;   // o céu (skybox) fica de fora
        if (dbg() & 1) fog.enabled = false;
        view_->setFogOptions(fog);
        // exposição do dia/noite: a câmera "abre a íris" à noite (EV baixo) para o luar ser visível
        const float night = 1.0f - std::clamp((sun.elevation + 0.05f) / 0.3f, 0.0f, 1.0f);
        camera_->setExposure(16.0f, 1.0f / 125.0f, 200.0f * (1.0f + 3.0f * night));
    }

    /// RGBA8 com cadeia de mips gerada pela GPU (RGBA8 é renderável em qualquer GLES 3.0/Vulkan) — com GEN_MIPMAPPABLE.
    static Texture* uploadRgba8(Engine& e, std::uint32_t res, const std::vector<std::uint8_t>& px, bool srgb) {
        const auto levels = static_cast<std::uint8_t>(std::floor(std::log2(static_cast<double>(res))) + 1);
        Texture* t = Texture::Builder().width(res).height(res).levels(levels).sampler(Texture::Sampler::SAMPLER_2D)
                         .format(srgb ? Texture::InternalFormat::SRGB8_A8 : Texture::InternalFormat::RGBA8)
                         .usage(Texture::Usage::DEFAULT | Texture::Usage::GEN_MIPMAPPABLE).build(e);
        if (!t) return nullptr;
        auto* heap = new std::vector<std::uint8_t>(px);
        Texture::PixelBufferDescriptor pb(heap->data(), heap->size(), Texture::Format::RGBA, Texture::Type::UBYTE,
            [](void*, size_t, void* user) { delete static_cast<std::vector<std::uint8_t>*>(user); }, heap);
        t->setImage(e, 0, std::move(pb));
        t->generateMipmaps(e);
        return t;
    }
    void bindProceduralTextures() {
        if (!engine_ || !instance_ || !propInstance_) return;
        const std::uint32_t res = plan_.shadowMapSize >= 1024 ? 512U : 256U;
        const ProcTexture rock = synthesizeSurface(ProcSurface::Rock, res), bark = synthesizeSurface(ProcSurface::Bark, res / 2U);
        rockA_ = uploadRgba8(*engine_, rock.res, rock.albedo, true);  rockD_ = uploadRgba8(*engine_, rock.res, rock.detail, false);
        barkA_ = uploadRgba8(*engine_, bark.res, bark.albedo, true);  barkD_ = uploadRgba8(*engine_, bark.res, bark.detail, false);
        if (!rockA_ || !rockD_ || !barkA_ || !barkD_) return;
        TextureSampler smp(TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR, TextureSampler::MagFilter::LINEAR, TextureSampler::WrapMode::REPEAT);
        smp.setAnisotropy(4.0f);
        for (MaterialInstance* mi : {instance_, propInstance_}) {
            mi->setParameter("rockAlbedo", rockA_, smp); mi->setParameter("rockDetail", rockD_, smp);
            mi->setParameter("barkAlbedo", barkA_, smp); mi->setParameter("barkDetail", barkD_, smp);
            mi->setParameter("timeSec", 0.0f);
        }
    }
    void destroyProceduralTextures() {
        if (!engine_) return;
        for (Texture** t : {&rockA_, &rockD_, &barkA_, &barkD_}) if (*t) { engine_->destroy(*t); *t = nullptr; }
    }
    Texture* rockA_ = nullptr; Texture* rockD_ = nullptr; Texture* barkA_ = nullptr; Texture* barkD_ = nullptr;
    Texture* skyTex_ = nullptr; Texture* irrTex_ = nullptr; IndirectLight* ibl_ = nullptr;
    float skyKeyHour_ = -100.0f, skyKeyCloud_ = -1.0f;
    MaterialInstance* propInstance_ = nullptr; MaterialInstance* waterInstance_ = nullptr; Material* waterMaterial_ = nullptr;
    std::vector<std::uint8_t> capturePixels_; bool captureDone_ = false; int captureW_ = 0, captureH_ = 0; bool wantCapture_ = false;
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
    std::chrono::steady_clock::time_point t0_ = std::chrono::steady_clock::now(); bool realHeadless_ = false;
    std::unique_ptr<ContinentalScene> cont_; const char* contTier_ = nullptr;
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
