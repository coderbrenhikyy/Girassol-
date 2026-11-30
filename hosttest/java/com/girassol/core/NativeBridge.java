// Projeto Girassol v3.1.0 — espelho Java (JVM host) de app/src/main/kotlin/com/girassol/core/NativeBridge.kt.
// Mesmas assinaturas JNI: permite validar a ponte nativa no CI sem emulador Android.
package com.girassol.core;

public final class NativeBridge {
    private NativeBridge() {}

    static {
        final String explicit = System.getProperty("girassol.jni.path");
        if (explicit != null && !explicit.isEmpty()) System.load(explicit);
        else System.loadLibrary("girassol_jni");
    }

    public static native long nativeCreate(long seed, long totalRamBytes, long availRamBytes, int bigCores, double perfFactor, boolean lowMemory);
    public static native void nativeDestroy(long handle);
    public static native int nativeStep(long handle, int ticks);
    public static native String nativeSnapshotJson(long handle, int maxCitizens, int maxLogLines);
    public static native float[] nativeMapLayers(long handle);
    public static native int nativeSide(long handle);
    public static native long nativeStateHash(long handle);
    public static native boolean nativeOpenDb(long handle, String path);
    public static native boolean nativeSetLlmModel(long handle, String ggufPath, int nCtx, int nThreads);
    public static native short[] nativeSynthesizeVoice(long handle, int citizenId, String text, int sampleRate);
    public static native boolean nativeForceEvent(long handle, int type, double x, double y, double intensity);
    public static native void nativeTrim(long handle, int level);
    public static native int nativeCatchUp(long handle, double elapsedRealSeconds, int maxTicks);
    public static native void nativeSetTimeScale(long handle, double simSecondsPerRealSecond);
    public static native void nativeFlush(long handle);
    public static native String nativeCitizenDetail(long handle, int citizenId);
    // Lote 3 — GiraV10OmegaEngine (somente aba Mundo)
    public static native String nativeOmegaJson(long handle);
    public static native String nativeCognitionJson(long handle, int citizenId);
    public static native String nativeMicroscope(long handle, int sampleType, int x, int y, int citizenId, double magnification);
    public static native String nativeMicroscopeStep(long handle, double dtSeconds);
    public static native void nativeSetSilentVigil(long handle, boolean on);
    public static native boolean nativeSilentVigil(long handle);
    public static native void nativeSetCamera(long handle, int mode, double x, double y, int followCitizenId);
    public static native String nativeObserverJson(long handle, double dtSeconds);
    public static native short[] nativeAudioRender(long handle, int frames, int sampleRate);
    public static native String nativePoseJson(long handle, int citizenId);
    public static native String nativeGraphicsPlan(long handle, int thermalStatus, boolean batterySaver, String hardware, String socModel, int refreshHz);
    public static native String nativeThermalSample(long handle, double socC, double batteryC, double ambientC, double powerW, double batteryPct, boolean charging, boolean batterySaver, int thermalStatus, double dtSeconds);
    public static native String nativeMbv1Evaluate(long handle, String id, String parentId, int generation, int rank, long sizeBytes, int nEval, int falsePositives, double klMean, double p95LatencyMs, double energyJPerToken, double thermalHeadroomC);
    public static native boolean nativeTlvSave(long handle, String path);
    public static native boolean nativeTlvLoad(long handle, String path);
    public static native int nativeTlvSize(long handle);
    public static native String nativeThermalSampleHal(long handle, double socC, double batteryC, double ambientC, double powerW, double batteryPct, boolean charging, boolean batterySaver, int thermalStatus, double dtSeconds, double thermalHeadroom, double forecastSeconds, String socManufacturer, String socModel);
    public static native String nativeMbv1EvaluateSequential(long handle, String id, String parentId, int generation, int rank, long sizeBytes, byte[] probes, double klMean, double p95LatencyMs, double energyJPerToken, double thermalHeadroomC);
    public static native String nativeAutoloadModel(long handle, String modelsDir, int nThreads);
    public static native String nativeBuildInfo();
    public static native boolean nativeContinentalGoto(long handle, int region);
    public static native String nativeContinentalJson(long handle);
    public static native void nativeSetGpuRenderer(long handle, String renderer);
    public static native void nativeSetContinental(long handle, boolean on);
    public static native String nativePlanTier(long totalRamBytes, long availRamBytes, int bigCores, double perfFactor, boolean lowMemory);
}
