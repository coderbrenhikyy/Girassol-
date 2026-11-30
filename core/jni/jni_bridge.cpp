// Projeto Girassol v3.1.0 — jni_bridge.cpp
// Ponte JNI blindada para com.girassol.core.NativeBridge.
// Regras: (1) nenhum ponteiro nativo cruza a fronteira — o Java só recebe handles opacos (jlong id);
// (2) toda entrada é validada (nullptr, faixa); (3) toda exceção C++ é capturada e convertida em
// exceção Java; (4) após cada chamada JNI que pode lançar, ExceptionCheck; (5) recursos JNI liberados
// por RAII (strings UTF, arrays locais).
#include "girassol/engine.hpp"
#include "girassol/giraos.hpp"

#include <jni.h>
#if defined(__ANDROID__)
#include <android/native_window.h>
#include <android/native_window_jni.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

using girassol::Engine;

namespace {

std::mutex gRegMu;
std::map<jlong, std::shared_ptr<Engine>> gEngines;
#if defined(__ANDROID__)
std::map<jlong, ANativeWindow*> gNativeWindows;
#endif
std::atomic<jlong> gNextHandle{1};
std::mutex gVfsMu;
std::map<std::string, std::shared_ptr<girassol::os::GirassolVFS>> gVfs;
std::map<std::string, std::shared_ptr<girassol::os::GiraTriggerEngine>> gTriggers;

std::shared_ptr<girassol::os::GirassolVFS> acquireVfs(const std::string& root) {
    if (root.empty() || root.size() > 4096U) throw std::invalid_argument("raiz GiraOS invalida");
    const auto key = std::filesystem::absolute(root).lexically_normal().string();
    std::lock_guard lock(gVfsMu);
    const auto found = gVfs.find(key);
    if (found != gVfs.end()) return found->second;
    auto fs = std::make_shared<girassol::os::GirassolVFS>(key);
    gVfs.emplace(key, fs);
    return fs;
}

std::shared_ptr<girassol::os::GiraTriggerEngine> acquireTrigger(const std::string& root) {
    const auto fs = acquireVfs(root);
    const auto key = fs->root().string();
    std::lock_guard lock(gVfsMu);
    auto& trigger = gTriggers[key];
    if (!trigger) trigger = std::make_shared<girassol::os::GiraTriggerEngine>();
    return trigger;
}

std::shared_ptr<Engine> lookup(jlong h) {
    std::lock_guard lk(gRegMu);
    const auto it = gEngines.find(h);
    return it == gEngines.end() ? nullptr : it->second;
}

void throwJava(JNIEnv* env, const char* cls, const std::string& msg) {
    if (!env || env->ExceptionCheck()) return;           // não sobrescreve exceção pendente
    jclass c = env->FindClass(cls);
    if (!c) { env->ExceptionClear(); c = env->FindClass("java/lang/RuntimeException"); }
    if (c) { env->ThrowNew(c, msg.c_str()); env->DeleteLocalRef(c); }
}

/// RAII para GetStringUTFChars/ReleaseStringUTFChars (MUTF-8; o Kotlin envia texto já normalizado).
class JStr {
public:
    JStr(JNIEnv* env, jstring s) : env_(env), s_(s) {
        if (env_ && s_) c_ = env_->GetStringUTFChars(s_, nullptr);
    }
    ~JStr() { if (c_) env_->ReleaseStringUTFChars(s_, c_); }
    JStr(const JStr&) = delete;
    JStr& operator=(const JStr&) = delete;
    [[nodiscard]] bool ok() const noexcept { return c_ != nullptr; }
    [[nodiscard]] std::string str() const { return c_ ? std::string(c_) : std::string(); }
private:
    JNIEnv* env_; jstring s_; const char* c_ = nullptr;
};

/// Constrói jstring a partir de UTF-8 padrão. NewStringUTF espera MUTF-8; convertemos via
/// byte[] + new String(bytes, "UTF-8") para preservar acentos e caracteres fora do BMP.
jstring toJString(JNIEnv* env, const std::string& s) {
    jbyteArray bytes = env->NewByteArray(static_cast<jsize>(s.size()));
    if (!bytes) return nullptr;
    env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(s.size()), reinterpret_cast<const jbyte*>(s.data()));
    if (env->ExceptionCheck()) { env->DeleteLocalRef(bytes); return nullptr; }
    jclass strCls = env->FindClass("java/lang/String");
    if (!strCls) { env->DeleteLocalRef(bytes); return nullptr; }
    jmethodID ctor = env->GetMethodID(strCls, "<init>", "([BLjava/lang/String;)V");
    jstring enc = env->NewStringUTF("UTF-8");
    jstring out = nullptr;
    if (ctor && enc) out = static_cast<jstring>(env->NewObject(strCls, ctor, bytes, enc));
    if (env->ExceptionCheck()) out = nullptr;
    if (enc) env->DeleteLocalRef(enc);
    env->DeleteLocalRef(strCls);
    env->DeleteLocalRef(bytes);
    return out;
}

girassol::DeviceProfile device(jlong total, jlong avail, jint cores, jdouble perf, jboolean low) {
    girassol::DeviceProfile d;
    d.totalRamBytes = total > 0 ? static_cast<std::uint64_t>(total) : 0;
    d.availRamBytes = avail > 0 ? static_cast<std::uint64_t>(avail) : d.totalRamBytes / 2;
    d.bigCores = std::clamp<int>(cores, 1, 64);
    d.perfFactor = (perf > 0.05 && perf < 20.0) ? perf : 1.0;
    d.lowMemoryFlag = low == JNI_TRUE;
    return d;
}

template <class F, class R>
R guarded(JNIEnv* env, R fallback, F&& f) {
    if (!env) return fallback;
    try { return f(); }
    catch (const std::bad_alloc&) { throwJava(env, "java/lang/OutOfMemoryError", "girassol: memoria nativa insuficiente"); }
    catch (const girassol::DbError& e) { throwJava(env, "java/lang/IllegalStateException", std::string("girassol db: ") + e.what()); }
    catch (const std::exception& e) { throwJava(env, "java/lang/IllegalStateException", std::string("girassol: ") + e.what()); }
    catch (...) { throwJava(env, "java/lang/IllegalStateException", "girassol: erro nativo desconhecido"); }
    return fallback;
}

std::shared_ptr<Engine> require(JNIEnv* env, jlong h) {
    auto e = lookup(h);
    if (!e) throwJava(env, "java/lang/IllegalArgumentException", "handle invalido ou ja destruido: " + std::to_string(h));
    return e;
}

} // namespace

extern "C" {

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    JNIEnv* env = nullptr;
    if (!vm || vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) return JNI_ERR;
    return JNI_VERSION_1_6;
}

JNIEXPORT jlong JNICALL Java_com_girassol_core_NativeBridge_nativeCreate(JNIEnv* env, jclass, jlong seed, jlong total, jlong avail, jint cores, jdouble perf, jboolean low) {
    return guarded(env, jlong{0}, [&] {
        auto e = std::make_shared<Engine>(static_cast<std::uint64_t>(seed), device(total, avail, cores, perf, low));
        const jlong h = gNextHandle.fetch_add(1);
        std::lock_guard lk(gRegMu);
        gEngines.emplace(h, std::move(e));
        return h;
    });
}

JNIEXPORT void JNICALL Java_com_girassol_core_NativeBridge_nativeDestroy(JNIEnv* env, jclass, jlong h) {
    guarded(env, 0, [&] {
        std::shared_ptr<Engine> dying;
#if defined(__ANDROID__)
        ANativeWindow* window = nullptr;
#endif
        {
            std::lock_guard lk(gRegMu);
            const auto it = gEngines.find(h);
            if (it != gEngines.end()) { dying = std::move(it->second); gEngines.erase(it); }
#if defined(__ANDROID__)
            const auto wi = gNativeWindows.find(h);
            if (wi != gNativeWindows.end()) { window = wi->second; gNativeWindows.erase(wi); }
#endif
        }
        if (dying) dying->detachGraphicsSurface();
#if defined(__ANDROID__)
        if (window) ANativeWindow_release(window);
#endif
        return 0;
    });
}

JNIEXPORT jint JNICALL Java_com_girassol_core_NativeBridge_nativeStep(JNIEnv* env, jclass, jlong h, jint ticks) {
    return guarded(env, jint{-1}, [&] { auto e = require(env, h); return e ? static_cast<jint>(e->step(ticks)) : jint{-1}; });
}

JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeSnapshotJson(JNIEnv* env, jclass, jlong h, jint maxCit, jint maxLines) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        auto e = require(env, h);
        return e ? toJString(env, e->snapshotJson(maxCit, maxLines)) : nullptr;
    });
}

JNIEXPORT jfloatArray JNICALL Java_com_girassol_core_NativeBridge_nativeMapLayers(JNIEnv* env, jclass, jlong h) {
    return guarded(env, static_cast<jfloatArray>(nullptr), [&]() -> jfloatArray {
        auto e = require(env, h);
        if (!e) return nullptr;
        const auto v = e->mapLayers();
        jfloatArray arr = env->NewFloatArray(static_cast<jsize>(v.size()));
        if (!arr) return nullptr;   // OutOfMemoryError já pendente
        env->SetFloatArrayRegion(arr, 0, static_cast<jsize>(v.size()), v.data());
        if (env->ExceptionCheck()) { env->DeleteLocalRef(arr); return nullptr; }
        return arr;
    });
}

JNIEXPORT jint JNICALL Java_com_girassol_core_NativeBridge_nativeSide(JNIEnv* env, jclass, jlong h) {
    return guarded(env, jint{0}, [&] { auto e = require(env, h); return e ? static_cast<jint>(e->side()) : jint{0}; });
}

JNIEXPORT jlong JNICALL Java_com_girassol_core_NativeBridge_nativeStateHash(JNIEnv* env, jclass, jlong h) {
    return guarded(env, jlong{0}, [&] { auto e = require(env, h); return e ? static_cast<jlong>(e->stateHash()) : jlong{0}; });
}

JNIEXPORT jboolean JNICALL Java_com_girassol_core_NativeBridge_nativeOpenDb(JNIEnv* env, jclass, jlong h, jstring path) {
    return guarded(env, jboolean{JNI_FALSE}, [&]() -> jboolean {
        auto e = require(env, h);
        if (!e) return JNI_FALSE;
        if (!path) { throwJava(env, "java/lang/NullPointerException", "path nulo"); return JNI_FALSE; }
        JStr p(env, path);
        if (!p.ok()) return JNI_FALSE;
        e->openDatabase(p.str());
        return JNI_TRUE;
    });
}

JNIEXPORT jboolean JNICALL Java_com_girassol_core_NativeBridge_nativeSetLlmModel(JNIEnv* env, jclass, jlong h, jstring path, jint nCtx, jint nThreads) {
    return guarded(env, jboolean{JNI_FALSE}, [&]() -> jboolean {
        auto e = require(env, h);
        if (!e || !path) return JNI_FALSE;
        JStr p(env, path);
        if (!p.ok()) return JNI_FALSE;
        std::string err;
        return e->setLlmModel(p.str(), nCtx, nThreads, &err) ? JNI_TRUE : JNI_FALSE;
    });
}

JNIEXPORT jshortArray JNICALL Java_com_girassol_core_NativeBridge_nativeSynthesizeVoice(JNIEnv* env, jclass, jlong h, jint citizenId, jstring text, jint sampleRate) {
    return guarded(env, static_cast<jshortArray>(nullptr), [&]() -> jshortArray {
        auto e = require(env, h);
        if (!e || !text || citizenId < 0) return nullptr;
        JStr t(env, text);
        if (!t.ok()) return nullptr;
        const auto pcm = e->synthesize(static_cast<std::uint32_t>(citizenId), t.str(), sampleRate);
        jshortArray arr = env->NewShortArray(static_cast<jsize>(pcm.size()));
        if (!arr) return nullptr;
        if (!pcm.empty()) env->SetShortArrayRegion(arr, 0, static_cast<jsize>(pcm.size()), pcm.data());
        if (env->ExceptionCheck()) { env->DeleteLocalRef(arr); return nullptr; }
        return arr;
    });
}

JNIEXPORT jboolean JNICALL Java_com_girassol_core_NativeBridge_nativeForceEvent(JNIEnv* env, jclass, jlong h, jint type, jdouble x, jdouble y, jdouble intensity) {
    return guarded(env, jboolean{JNI_FALSE}, [&]() -> jboolean {
        auto e = require(env, h);
        return (e && e->forceEvent(type, x, y, intensity)) ? JNI_TRUE : JNI_FALSE;
    });
}

JNIEXPORT void JNICALL Java_com_girassol_core_NativeBridge_nativeTrim(JNIEnv* env, jclass, jlong h, jint level) {
    guarded(env, 0, [&] { auto e = require(env, h); if (e) e->trim(static_cast<girassol::TrimLevel>(std::clamp<int>(level, 0, 80))); return 0; });
}

JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativePlanTier(JNIEnv* env, jclass, jlong total, jlong avail, jint cores, jdouble perf, jboolean low) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        return toJString(env, Engine::planJson(girassol::MemoryTierManager::plan(device(total, avail, cores, perf, low))));
    });
}

// ── Lote 2: relógio contínuo, escala de tempo, flush (onStop) e ficha do cidadão ──
JNIEXPORT jint JNICALL Java_com_girassol_core_NativeBridge_nativeCatchUp(JNIEnv* env, jclass, jlong h, jdouble elapsedSec, jint maxTicks) {
    return guarded(env, jint{-1}, [&] { auto e = require(env, h); return e ? static_cast<jint>(e->catchUp(elapsedSec, maxTicks)) : jint{-1}; });
}

JNIEXPORT void JNICALL Java_com_girassol_core_NativeBridge_nativeSetTimeScale(JNIEnv* env, jclass, jlong h, jdouble scale) {
    guarded(env, 0, [&] { auto e = require(env, h); if (e) e->setTimeScale(scale); return 0; });
}

JNIEXPORT void JNICALL Java_com_girassol_core_NativeBridge_nativeFlush(JNIEnv* env, jclass, jlong h) {
    guarded(env, 0, [&] { auto e = require(env, h); if (e) e->flush(); return 0; });
}

JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeCitizenDetail(JNIEnv* env, jclass, jlong h, jint citizenId) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        auto e = require(env, h);
        if (!e) return nullptr;
        if (citizenId < 0) return toJString(env, "{}");
        return toJString(env, e->citizenDetailJson(static_cast<std::uint32_t>(citizenId)));
    });
}


} // extern "C"

// ── Lote 3: GiraV10OmegaEngine — SOMENTE aba Mundo (observação, ciência e manipulação da simulação) ──
namespace {
jstring jsonCall(JNIEnv* env, jlong h, const std::function<std::string(Engine&)>& f) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        auto e = require(env, h);
        return e ? toJString(env, f(*e)) : nullptr;
    });
}
jshortArray toShortArray(JNIEnv* env, const std::vector<std::int16_t>& pcm) {
    jshortArray arr = env->NewShortArray(static_cast<jsize>(pcm.size()));
    if (!arr) return nullptr;
    if (!pcm.empty()) env->SetShortArrayRegion(arr, 0, static_cast<jsize>(pcm.size()), pcm.data());
    if (env->ExceptionCheck()) { env->DeleteLocalRef(arr); return nullptr; }
    return arr;
}
double finiteOr(jdouble v, double fb, double lo, double hi) { return std::isfinite(v) ? std::clamp(static_cast<double>(v), lo, hi) : fb; }
} // namespace

extern "C" {

JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeOmegaJson(JNIEnv* env, jclass, jlong h) {
    return jsonCall(env, h, [](Engine& e) { return e.omegaJson(); });
}

JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeCognitionJson(JNIEnv* env, jclass, jlong h, jint citizenId) {
    return jsonCall(env, h, [&](Engine& e) { return citizenId < 0 ? std::string("{}") : e.cognitionJson(static_cast<std::uint32_t>(citizenId)); });
}

JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeMicroscope(JNIEnv* env, jclass, jlong h, jint type, jint x, jint y, jint citizenId, jdouble mag) {
    return jsonCall(env, h, [&](Engine& e) {
        if (type < 0 || type > 3) throw std::invalid_argument("tipo de amostra invalido (0..3)");
        return e.microscope(type, x, y, citizenId < 0 ? 0u : static_cast<std::uint32_t>(citizenId), finiteOr(mag, 400.0, 40.0, 50000.0));
    });
}

JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeMicroscopeStep(JNIEnv* env, jclass, jlong h, jdouble dtS) {
    return jsonCall(env, h, [&](Engine& e) { return e.microscopeStep(finiteOr(dtS, 0.033, 0.0, 1.0)); });
}

JNIEXPORT void JNICALL Java_com_girassol_core_NativeBridge_nativeSetSilentVigil(JNIEnv* env, jclass, jlong h, jboolean on) {
    guarded(env, 0, [&] { auto e = require(env, h); if (e) e->setSilentVigil(on == JNI_TRUE); return 0; });
}

JNIEXPORT jboolean JNICALL Java_com_girassol_core_NativeBridge_nativeSilentVigil(JNIEnv* env, jclass, jlong h) {
    return guarded(env, jboolean{JNI_FALSE}, [&]() -> jboolean { auto e = require(env, h); return (e && e->silentVigil()) ? JNI_TRUE : JNI_FALSE; });
}

JNIEXPORT void JNICALL Java_com_girassol_core_NativeBridge_nativeSetCamera(JNIEnv* env, jclass, jlong h, jint mode, jdouble x, jdouble y, jint follow) {
    guarded(env, 0, [&] {
        auto e = require(env, h);
        if (e) e->setCamera(std::clamp<int>(mode, 0, 2), finiteOr(x, 0.0, -1e6, 1e6), finiteOr(y, 0.0, -1e6, 1e6), follow < 0 ? 0u : static_cast<std::uint32_t>(follow));
        return 0;
    });
}

JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeObserverJson(JNIEnv* env, jclass, jlong h, jdouble dtS) {
    return jsonCall(env, h, [&](Engine& e) { return e.observerJson(finiteOr(dtS, 0.016, 0.0, 5.0)); });
}

JNIEXPORT jshortArray JNICALL Java_com_girassol_core_NativeBridge_nativeAudioRender(JNIEnv* env, jclass, jlong h, jint frames, jint sampleRate) {
    return guarded(env, static_cast<jshortArray>(nullptr), [&]() -> jshortArray {
        auto e = require(env, h);
        if (!e) return nullptr;
        const int sr = std::clamp<int>(sampleRate, 8000, 48000);
        const int fr = std::clamp<int>(frames, 0, sr * 2);   // no máximo 2 s por chamada
        return toShortArray(env, e->renderAudio(fr, sr));
    });
}

JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativePoseJson(JNIEnv* env, jclass, jlong h, jint citizenId) {
    return jsonCall(env, h, [&](Engine& e) { return citizenId < 0 ? std::string("{}") : e.poseJson(static_cast<std::uint32_t>(citizenId)); });
}

JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeGraphicsPlan(JNIEnv* env, jclass, jlong h, jint thermal, jboolean saver, jstring hardware, jstring socModel, jint refreshHz) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        auto e = require(env, h);
        if (!e) return nullptr;
        JStr hw(env, hardware), sm(env, socModel);
        return toJString(env, e->graphicsPlanJson(std::clamp<int>(thermal, 0, 6), saver == JNI_TRUE, hw.str(), sm.str(), std::clamp<int>(refreshHz, 30, 240)));
    });
}

JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeThermalSample(JNIEnv* env, jclass, jlong h, jdouble socC, jdouble batteryC, jdouble ambientC, jdouble powerW,
                                                                                   jdouble batteryPct, jboolean charging, jboolean saver, jint thermalStatus, jdouble dtS) {
    return jsonCall(env, h, [&](Engine& e) {
        girassol::mb::BiosphereInputs in;
        in.socTempC = finiteOr(socC, 35.0, -20.0, 120.0); in.batteryTempC = finiteOr(batteryC, 30.0, -20.0, 90.0);
        in.ambientC = finiteOr(ambientC, 25.0, -40.0, 60.0); in.powerW = finiteOr(powerW, 2.0, 0.0, 40.0);
        in.batteryPct = finiteOr(batteryPct, 80.0, 0.0, 100.0); in.charging = charging == JNI_TRUE; in.batterySaver = saver == JNI_TRUE;
        in.thermalStatus = std::clamp<int>(thermalStatus, 0, 6); in.dtS = finiteOr(dtS, 1.0, 0.01, 600.0);
        return e.thermalSample(in);
    });
}

JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeMbv1Evaluate(JNIEnv* env, jclass, jlong h, jstring id, jstring parentId, jint generation, jint rank,
                                                                                  jlong sizeBytes, jint nEval, jint falsePositives, jdouble klMean, jdouble p95Ms,
                                                                                  jdouble energyJ, jdouble headroomC) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        auto e = require(env, h);
        if (!e) return nullptr;
        if (!id) { throwJava(env, "java/lang/NullPointerException", "id nulo"); return nullptr; }
        if (nEval < 0 || falsePositives < 0 || falsePositives > nEval || sizeBytes < 0) {
            throwJava(env, "java/lang/IllegalArgumentException", "contagens invalidas (0 <= falsos positivos <= nEval, tamanho >= 0)");
            return nullptr;
        }
        JStr i(env, id), p(env, parentId);
        girassol::mb::LoraCandidate c;
        c.id = i.str(); c.parentId = p.str(); c.generation = std::max<int>(1, generation); c.rank = std::clamp<int>(rank, 1, 1024);
        c.sizeBytes = static_cast<std::uint64_t>(sizeBytes); c.nEval = nEval; c.falsePositives = falsePositives;
        c.klMean = finiteOr(klMean, 1e9, 0.0, 1e9); c.p95LatencyMs = finiteOr(p95Ms, 1e9, 0.0, 1e9); c.energyJPerToken = finiteOr(energyJ, 1e9, 0.0, 1e9);
        return toJString(env, e->evaluateLora(c, finiteOr(headroomC, 0.0, -100.0, 100.0)));
    });
}

// Pendência B: amostra térmica com Thermal HAL (PowerManager.getThermalHeadroom, API 30+).
// thermalHeadroom = NaN ⇒ indisponível ⇒ fallback RC por temperatura da bateria.
JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeThermalSampleHal(JNIEnv* env, jclass, jlong h, jdouble socC, jdouble batteryC, jdouble ambientC, jdouble powerW,
                                                                                      jdouble batteryPct, jboolean charging, jboolean saver, jint thermalStatus, jdouble dtS,
                                                                                      jdouble thermalHeadroom, jdouble forecastS, jstring socManufacturer, jstring socModel) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        auto e = require(env, h);
        if (!e) return nullptr;
        JStr man(env, socManufacturer), mod(env, socModel);
        girassol::mb::BiosphereInputs in;
        in.socTempC = finiteOr(socC, 35.0, -20.0, 120.0); in.batteryTempC = finiteOr(batteryC, 30.0, -20.0, 90.0);
        in.ambientC = finiteOr(ambientC, 25.0, -40.0, 60.0); in.powerW = finiteOr(powerW, 2.0, 0.0, 40.0);
        in.batteryPct = finiteOr(batteryPct, 80.0, 0.0, 100.0); in.charging = charging == JNI_TRUE; in.batterySaver = saver == JNI_TRUE;
        in.thermalStatus = std::clamp<int>(thermalStatus, 0, 6); in.dtS = finiteOr(dtS, 1.0, 0.01, 600.0);
        // NaN é um valor legítimo ("indisponível"); valores fora de [0, 10] também viram NaN.
        in.thermalHeadroom = (std::isfinite(thermalHeadroom) && thermalHeadroom >= 0.0 && thermalHeadroom <= 10.0)
                                 ? static_cast<double>(thermalHeadroom) : std::numeric_limits<double>::quiet_NaN();
        in.forecastS = finiteOr(forecastS, 10.0, 0.0, 60.0);
        in.vendor = girassol::mb::socVendorFrom(man.str(), mod.str());
        return toJString(env, e->thermalSample(in));
    });
}

// Pendência D: portão MB-v1.0 sequencial. probes[i] ∈ {0,1} (1 = falso positivo), na ordem de execução.
JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeMbv1EvaluateSequential(JNIEnv* env, jclass, jlong h, jstring id, jstring parentId, jint generation, jint rank,
                                                                                            jlong sizeBytes, jbyteArray probes, jdouble klMean, jdouble p95Ms,
                                                                                            jdouble energyJ, jdouble headroomC) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        auto e = require(env, h);
        if (!e) return nullptr;
        if (!id) { throwJava(env, "java/lang/NullPointerException", "id nulo"); return nullptr; }
        if (!probes) { throwJava(env, "java/lang/NullPointerException", "sondas nulas"); return nullptr; }
        if (sizeBytes < 0) { throwJava(env, "java/lang/IllegalArgumentException", "tamanho negativo"); return nullptr; }
        const jsize n = env->GetArrayLength(probes);
        if (n < 0 || n > (1 << 20)) { throwJava(env, "java/lang/IllegalArgumentException", "numero de sondas invalido (0..1048576)"); return nullptr; }
        std::vector<std::uint8_t> v(static_cast<std::size_t>(n));
        if (n > 0) env->GetByteArrayRegion(probes, 0, n, reinterpret_cast<jbyte*>(v.data()));
        if (env->ExceptionCheck()) return nullptr;
        for (auto& b : v) {
            if (b > 1) { throwJava(env, "java/lang/IllegalArgumentException", "sonda deve ser 0 ou 1"); return nullptr; }
        }
        JStr i(env, id), p(env, parentId);
        girassol::mb::LoraCandidate c;
        c.id = i.str(); c.parentId = p.str(); c.generation = std::max<int>(1, generation); c.rank = std::clamp<int>(rank, 1, 1024);
        c.sizeBytes = static_cast<std::uint64_t>(sizeBytes);
        c.klMean = finiteOr(klMean, 1e9, 0.0, 1e9); c.p95LatencyMs = finiteOr(p95Ms, 1e9, 0.0, 1e9); c.energyJPerToken = finiteOr(energyJ, 1e9, 0.0, 1e9);
        return toJString(env, e->evaluateLoraSequential(c, v, finiteOr(headroomC, 0.0, -100.0, 100.0)));
    });
}

// Pendência A: carrega automaticamente o maior .gguf que cabe no tier (modelo sempre fora do APK).
JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeAutoloadModel(JNIEnv* env, jclass, jlong h, jstring modelsDir, jint nThreads) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        auto e = require(env, h);
        if (!e) return nullptr;
        if (!modelsDir) { throwJava(env, "java/lang/NullPointerException", "diretorio de modelos nulo"); return nullptr; }
        JStr d(env, modelsDir); if (!d.ok()) return nullptr;
        return toJString(env, e->autoloadModel(d.str(), std::clamp<int>(nThreads, 1, 8)));
    });
}

// Diagnóstico de build: backends reais compilados no .so (verificado no CI/NDK).
JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeBuildInfo(JNIEnv* env, jclass) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
#if defined(GIRASSOL_WITH_FILAMENT)
        constexpr bool fil = true;
#else
        constexpr bool fil = false;
#endif
        std::string j = std::string("{\"llama\":") + (girassol::llamaCompiled() ? "true" : "false") + ",\"filament\":" + (fil ? "true" : "false") + "}";
        return toJString(env, j);
    });
}

JNIEXPORT jboolean JNICALL Java_com_girassol_core_NativeBridge_nativeTlvSave(JNIEnv* env, jclass, jlong h, jstring path) {
    return guarded(env, jboolean{JNI_FALSE}, [&]() -> jboolean {
        auto e = require(env, h);
        if (!e) return JNI_FALSE;
        if (!path) { throwJava(env, "java/lang/NullPointerException", "path nulo"); return JNI_FALSE; }
        JStr p(env, path); if (!p.ok()) return JNI_FALSE;
        std::string err;
        return e->saveTlv(p.str(), &err) ? JNI_TRUE : JNI_FALSE;
    });
}

JNIEXPORT jboolean JNICALL Java_com_girassol_core_NativeBridge_nativeTlvLoad(JNIEnv* env, jclass, jlong h, jstring path) {
    return guarded(env, jboolean{JNI_FALSE}, [&]() -> jboolean {
        auto e = require(env, h);
        if (!e) return JNI_FALSE;
        if (!path) { throwJava(env, "java/lang/NullPointerException", "path nulo"); return JNI_FALSE; }
        JStr p(env, path); if (!p.ok()) return JNI_FALSE;
        std::string err;
        return e->loadTlv(p.str(), &err) ? JNI_TRUE : JNI_FALSE;   // CRC inválido ⇒ false, estado intacto
    });
}

JNIEXPORT jint JNICALL Java_com_girassol_core_NativeBridge_nativeTlvSize(JNIEnv* env, jclass, jlong h) {
    return guarded(env, jint{-1}, [&] { auto e = require(env, h); return e ? static_cast<jint>(std::min<std::size_t>(e->tlvBytes().size(), 0x7fffffff)) : jint{-1}; });
}


JNIEXPORT jboolean JNICALL Java_com_girassol_core_NativeBridge_nativeGiraOsInit(JNIEnv* env, jclass, jstring root) {
    return guarded(env, jboolean{JNI_FALSE}, [&]() -> jboolean {
        if (!root) { throwJava(env, "java/lang/NullPointerException", "raiz GiraOS nula"); return JNI_FALSE; }
        JStr r(env, root); if (!r.ok()) return JNI_FALSE;
        (void)acquireVfs(r.str());
        return JNI_TRUE;
    });
}
JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeGiraOsCommand(JNIEnv* env, jclass, jstring root, jstring command) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        if (!root || !command) { throwJava(env, "java/lang/NullPointerException", "raiz/comando GiraOS nulo"); return nullptr; }
        JStr r(env, root), cmd(env, command);
        if (!r.ok() || !cmd.ok()) return nullptr;
        if (cmd.str().size() > 8192U) { throwJava(env, "java/lang/IllegalArgumentException", "comando excede 8192 bytes"); return nullptr; }
        auto fs = acquireVfs(r.str());
        girassol::os::GirassolShell shell(*fs);
        return toJString(env, shell.execute(cmd.str()));
    });
}
JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeGiraOsRead(JNIEnv* env, jclass, jstring root, jstring path) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        if (!root || !path) { throwJava(env, "java/lang/NullPointerException", "raiz/caminho GiraOS nulo"); return nullptr; }
        JStr r(env, root), p(env, path);
        if (!r.ok() || !p.ok()) return nullptr;
        if (p.str().size() > 1024U) { throwJava(env, "java/lang/IllegalArgumentException", "caminho GiraOS excede limite"); return nullptr; }
        auto fs = acquireVfs(r.str());
        return toJString(env, fs->readText(p.str()));
    });
}
JNIEXPORT jboolean JNICALL Java_com_girassol_core_NativeBridge_nativeGiraOsWrite(JNIEnv* env, jclass, jstring root, jstring path, jstring content) {
    return guarded(env, jboolean{JNI_FALSE}, [&]() -> jboolean {
        if (!root || !path || !content) { throwJava(env, "java/lang/NullPointerException", "entrada GiraOS nula"); return JNI_FALSE; }
        JStr r(env, root), p(env, path), data(env, content);
        if (!r.ok() || !p.ok() || !data.ok()) return JNI_FALSE;
        if (p.str().size() > 1024U || data.str().size() > 4U * 1024U * 1024U) {
            throwJava(env, "java/lang/IllegalArgumentException", "arquivo excede limite JNI GiraOS"); return JNI_FALSE;
        }
        auto fs = acquireVfs(r.str());
        fs->writeText(p.str(), data.str());
        return JNI_TRUE;
    });
}
JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeGiraOsList(JNIEnv* env, jclass, jstring root, jstring path) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        if (!root || !path) { throwJava(env, "java/lang/NullPointerException", "raiz/caminho GiraOS nulo"); return nullptr; }
        JStr r(env, root), p(env, path);
        if (!r.ok() || !p.ok()) return nullptr;
        auto fs = acquireVfs(r.str());
        const std::string base = p.str().empty() ? "" : fs->normalize(p.str());
        const auto names = fs->list(p.str());
        std::string output;
        for (const auto& name : names) {
            const auto item = fs->root() / base / name;
            output += std::filesystem::is_directory(item) ? "[DIR] " : "[FILE] ";
            output += name; output.push_back('\n');
        }
        return toJString(env, output);
    });
}
JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeGiraOsOpenDoc(JNIEnv* env, jclass, jstring root, jstring uri) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        if (!root || !uri) { throwJava(env, "java/lang/NullPointerException", "raiz/URI GiraOS nula"); return nullptr; }
        JStr r(env, root), u(env, uri);
        if (!r.ok() || !u.ok()) return nullptr;
        auto fs = acquireVfs(r.str());
        const auto page = girassol::os::GiraOfflineBrowser(*fs).open(u.str());
        return toJString(env, page.title + "\n\n" + page.body);
    });
}
JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeGiraOsInstallZip(JNIEnv* env, jclass, jstring root, jstring archive) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        if (!root || !archive) { throwJava(env, "java/lang/NullPointerException", "raiz/ZIP GiraOS nulo"); return nullptr; }
        JStr r(env, root), a(env, archive);
        if (!r.ok() || !a.ok()) return nullptr;
        auto fs = acquireVfs(r.str());
        return toJString(env, girassol::os::GiraZipInstaller(*fs).install(a.str()));
    });
}
JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeGiraOsValidate(JNIEnv* env, jclass, jstring root, jstring path, jint language, jstring code) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        if (!root || !path || !code) { throwJava(env, "java/lang/NullPointerException", "entrada IDE GiraOS nula"); return nullptr; }
        JStr r(env, root), p(env, path), source(env, code);
        if (!r.ok() || !p.ok() || !source.ok()) return nullptr;
        if (source.str().size() > 2U * 1024U * 1024U) { throwJava(env, "java/lang/IllegalArgumentException", "fonte excede 2 MiB"); return nullptr; }
        auto fs = acquireVfs(r.str());
        const int selected = std::clamp<int>(language, 0, 5);
        girassol::os::GiraIdeSuite ide(*fs);
        ide.open(p.str(), static_cast<girassol::os::IdeLanguage>(selected));
        ide.feed("i"); ide.insertText(source.str());
        ide.feed(std::string(1, static_cast<char>(27)));
        const auto diagnostics = ide.diagnostics();
        if (diagnostics.empty()) return toJString(env, "OK — nenhum erro estrutural detectado");
        std::string output;
        for (const auto& d : diagnostics) {
            output += d.severity + " linha " + std::to_string(d.line + 1U) + ", coluna " +
                      std::to_string(d.column + 1U) + ": " + d.message + "\n";
        }
        return toJString(env, output);
    });
}
JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeGiraOsStatus(JNIEnv* env, jclass, jstring root) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        if (!root) { throwJava(env, "java/lang/NullPointerException", "raiz GiraOS nula"); return nullptr; }
        JStr r(env, root); if (!r.ok()) return nullptr;
        auto fs = acquireVfs(r.str());
        const auto apps = fs->list("apps");
        const auto docs = fs->list("docs");
        std::string output = "GiraOS 3.1.0\nmodo: offline-first\nsandbox: ativo\nshell: deterministico\nIDE: modal\ncodec: TLV+CRC32\nZIP: manifesto + CRC + staging\ntrigger: monitor deterministico\n";
        output += "VFS bytes: " + std::to_string(fs->bytesUsed()) + "\napps: " + std::to_string(apps.size()) +
                  "\ndocumentos locais: " + std::to_string(docs.size()) + "\n";
        return toJString(env, output);
    });
}


JNIEXPORT jboolean JNICALL Java_com_girassol_core_NativeBridge_nativeGiraOsWriteBytes(JNIEnv* env, jclass, jstring root, jstring path, jbyteArray content) {
    return guarded(env, jboolean{JNI_FALSE}, [&]() -> jboolean {
        if (!root || !path || !content) { throwJava(env, "java/lang/NullPointerException", "entrada binaria GiraOS nula"); return JNI_FALSE; }
        JStr r(env, root), p(env, path);
        if (!r.ok() || !p.ok()) return JNI_FALSE;
        const jsize length = env->GetArrayLength(content);
        if (env->ExceptionCheck()) return JNI_FALSE;
        if (length < 0 || length > 256 * 1024 * 1024) {
            throwJava(env, "java/lang/IllegalArgumentException", "arquivo binario GiraOS excede 256 MiB"); return JNI_FALSE;
        }
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
        if (length > 0) {
            env->GetByteArrayRegion(content, 0, length, reinterpret_cast<jbyte*>(bytes.data()));
            if (env->ExceptionCheck()) return JNI_FALSE;
        }
        auto fs = acquireVfs(r.str());
        fs->write(p.str(), bytes);
        return JNI_TRUE;
    });
}


JNIEXPORT jboolean JNICALL Java_com_girassol_core_NativeBridge_nativeGiraOsCodecEncode(JNIEnv* env, jclass, jstring root, jstring source, jstring destination, jint format) {
    return guarded(env, jboolean{JNI_FALSE}, [&]() -> jboolean {
        if (!root || !source || !destination) { throwJava(env, "java/lang/NullPointerException", "entrada do codec nula"); return JNI_FALSE; }
        JStr r(env, root), s(env, source), d(env, destination);
        if (!r.ok() || !s.ok() || !d.ok()) return JNI_FALSE;
        if (format < 1 || format > 6) { throwJava(env, "java/lang/IllegalArgumentException", "formato de arquivo desconhecido"); return JNI_FALSE; }
        auto fs = acquireVfs(r.str());
        const auto payload = fs->read(s.str());
        fs->write(d.str(), girassol::os::UniversalFileCodec::encode(static_cast<girassol::os::FileFormat>(format), payload));
        return JNI_TRUE;
    });
}
JNIEXPORT jboolean JNICALL Java_com_girassol_core_NativeBridge_nativeGiraOsCodecDecode(JNIEnv* env, jclass, jstring root, jstring source, jstring destination) {
    return guarded(env, jboolean{JNI_FALSE}, [&]() -> jboolean {
        if (!root || !source || !destination) { throwJava(env, "java/lang/NullPointerException", "entrada do codec nula"); return JNI_FALSE; }
        JStr r(env, root), s(env, source), d(env, destination);
        if (!r.ok() || !s.ok() || !d.ok()) return JNI_FALSE;
        auto fs = acquireVfs(r.str());
        fs->write(d.str(), girassol::os::UniversalFileCodec::decode(fs->read(s.str())));
        return JNI_TRUE;
    });
}
JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeGiraOsCodecInspect(JNIEnv* env, jclass, jstring root, jstring path) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        if (!root || !path) { throwJava(env, "java/lang/NullPointerException", "entrada do codec nula"); return nullptr; }
        JStr r(env, root), p(env, path);
        if (!r.ok() || !p.ok()) return nullptr;
        const auto bytes = acquireVfs(r.str())->read(p.str());
        const auto format = girassol::os::UniversalFileCodec::inspect(bytes);
        const char* names[] = {"invalid", "text", "json", "markdown", "audio", "package", "tlv"};
        const auto index = static_cast<unsigned>(format);
        std::string report = "formato: " + std::string(index < 7U ? names[index] : "unknown") +
                             "\ntamanho: " + std::to_string(bytes.size()) + " bytes";
        if (bytes.size() >= 4U && bytes[0] == 'G' && bytes[1] == 'T' && bytes[2] == 'L' && bytes[3] == 'V') {
            (void)girassol::os::UniversalFileCodec::decode(bytes);
            report += "\nTLV v1: válido\nCRC32: válido";
        } else report += "\narquivo bruto: sem envelope TLV";
        return toJString(env, report);
    });
}
JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeGiraOsTrigger(JNIEnv* env, jclass, jstring root, jdouble memoryPressure, jdouble thermalCelsius, jboolean stateCorrupt, jboolean moduleFailure) {
    return guarded(env, static_cast<jstring>(nullptr), [&]() -> jstring {
        if (!root) { throwJava(env, "java/lang/NullPointerException", "raiz do TriggerEngine nula"); return nullptr; }
        JStr r(env, root); if (!r.ok()) return nullptr;
        girassol::os::TriggerSignals signals;
        signals.memoryPressure = std::isfinite(memoryPressure) ? std::clamp(memoryPressure, 0.0, 1.0) : 1.0;
        signals.thermalCelsius = std::isfinite(thermalCelsius) ? std::clamp(thermalCelsius, -40.0, 150.0) : 90.0;
        signals.stateCorrupt = stateCorrupt == JNI_TRUE;
        signals.moduleFailure = moduleFailure == JNI_TRUE;
        const auto decision = acquireTrigger(r.str())->evaluate(signals);
        const char* actions[] = {"none", "throttle", "restore_snapshot", "safe_mode"};
        const auto index = static_cast<unsigned>(decision.action);
        return toJString(env, std::string("acao: ") + (index < 4U ? actions[index] : "unknown") +
            "\nsequencia: " + std::to_string(decision.sequence) + "\nmotivo: " + decision.reason);
    });
}

JNIEXPORT jboolean JNICALL Java_com_girassol_core_NativeBridge_nativeGraphicsAttach(
    JNIEnv* env, jclass, jlong h, jobject surface, jint width, jint height, jstring materialDir) {
    return guarded(env, jboolean{JNI_FALSE}, [&]() -> jboolean {
        auto e = require(env, h);
        if (!e) return JNI_FALSE;
        if (!surface || !materialDir) {
            throwJava(env, "java/lang/NullPointerException", "surface/materialDir nulo");
            return JNI_FALSE;
        }
        if (width <= 0 || height <= 0) return JNI_FALSE;
        JStr dir(env, materialDir);
        if (!dir.ok()) return JNI_FALSE;
#if defined(__ANDROID__)
        ANativeWindow* window = ANativeWindow_fromSurface(env, surface);
        if (!window) return JNI_FALSE;
        ANativeWindow* previous = nullptr;
        {
            std::lock_guard lk(gRegMu);
            const auto it = gNativeWindows.find(h);
            if (it != gNativeWindows.end()) { previous = it->second; gNativeWindows.erase(it); }
        }
        if (previous) {
            e->detachGraphicsSurface();
            ANativeWindow_release(previous);
        }
        if (!e->attachGraphicsSurface(window, width, height, dir.str())) {
            ANativeWindow_release(window);
            return JNI_FALSE;
        }
        {
            std::lock_guard lk(gRegMu);
            gNativeWindows[h] = window;
        }
        return JNI_TRUE;
#else
        (void)surface; (void)dir;
        return JNI_FALSE;
#endif
    });
}

JNIEXPORT void JNICALL Java_com_girassol_core_NativeBridge_nativeGraphicsResize(JNIEnv* env, jclass, jlong h, jint width, jint height) {
    guarded(env, 0, [&] {
        auto e = require(env, h);
        if (e && width > 0 && height > 0) e->resizeGraphicsSurface(width, height);
        return 0;
    });
}

JNIEXPORT void JNICALL Java_com_girassol_core_NativeBridge_nativeGraphicsDetach(JNIEnv* env, jclass, jlong h) {
    guarded(env, 0, [&] {
        auto e = require(env, h);
        if (e) e->detachGraphicsSurface();
#if defined(__ANDROID__)
        ANativeWindow* window = nullptr;
        {
            std::lock_guard lk(gRegMu);
            const auto it = gNativeWindows.find(h);
            if (it != gNativeWindows.end()) { window = it->second; gNativeWindows.erase(it); }
        }
        if (window) ANativeWindow_release(window);
#endif
        return 0;
    });
}

JNIEXPORT jboolean JNICALL Java_com_girassol_core_NativeBridge_nativeGraphicsRender(JNIEnv* env, jclass, jlong h) {
    return guarded(env, jboolean{JNI_FALSE}, [&] {
        auto e = require(env, h);
        return e && e->renderGraphicsFrame() ? JNI_TRUE : JNI_FALSE;
    });
}

JNIEXPORT void JNICALL Java_com_girassol_core_NativeBridge_nativeGraphicsOrbit(JNIEnv* env, jclass, jlong h, jfloat yaw, jfloat pitch, jfloat zoom) {
    guarded(env, 0, [&] {
        auto e = require(env, h);
        if (e) e->orbitGraphicsCamera(yaw, pitch, zoom);
        return 0;
    });
}


// ───── Mundo continental (tamanho do Japão)
JNIEXPORT jboolean JNICALL Java_com_girassol_core_NativeBridge_nativeContinentalGoto(JNIEnv* env, jclass, jlong h, jint region) {
    return guarded(env, jboolean{JNI_FALSE}, [&]() -> jboolean { auto e = require(env, h); return (e && e->continentalGoto(static_cast<int>(region))) ? JNI_TRUE : JNI_FALSE; });
}

JNIEXPORT jstring JNICALL Java_com_girassol_core_NativeBridge_nativeContinentalJson(JNIEnv* env, jclass, jlong h) {
    return jsonCall(env, h, [](Engine& e) { return e.continentalJson(); });
}

JNIEXPORT void JNICALL Java_com_girassol_core_NativeBridge_nativeSetGpuRenderer(JNIEnv* env, jclass, jlong h, jstring renderer) {
    guarded(env, 0, [&] {
        auto e = require(env, h);
        if (!e || !renderer) return 0;
        JStr r(env, renderer);
        if (r.ok()) e->setGpuRenderer(r.str());
        return 0;
    });
}

JNIEXPORT void JNICALL Java_com_girassol_core_NativeBridge_nativeSetContinental(JNIEnv* env, jclass, jlong h, jboolean on) {
    guarded(env, 0, [&] { auto e = require(env, h); if (e) e->setContinental(on == JNI_TRUE); return 0; });
}

} // extern "C"