// Projeto Girassol — teste de estresse do laço do SimulationHub na JVM real (-Xcheck:jni): repete, por perfil de
// aparelho (2/4/8/12 GB), as mesmas chamadas que o app faz a cada quadro, com eventos forçados, painéis alternados,
// trim de memória, pausa/retomada, escala de tempo extrema e reabertura do banco. Falha em qualquer exceção JNI,
// retorno nulo inesperado, JSON malformado ou valor não finito.
package com.girassol.core;

import java.io.File;
import java.nio.file.Files;
import java.util.Random;

public final class HubStressTest {
    static int checks = 0, fails = 0;
    static void check(boolean ok, String what) { checks++; if (!ok) { fails++; System.out.println("  FALHA: " + what); } }

    static boolean balanced(String s) {
        if (s == null) return false;
        int d = 0; boolean str = false;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (str) { if (c == '\\') i++; else if (c == '"') str = false; continue; }
            if (c == '"') str = true; else if (c == '{' || c == '[') d++; else if (c == '}' || c == ']') d--;
            if (d < 0) return false;
        }
        return d == 0 && !str && !s.contains("NaN") && !s.contains("Infinity");
    }

    static void run(String name, long ram, int cores, boolean low, int frames, Random rnd, File dir) throws Exception {
        long GiB = 1L << 30;
        long h = NativeBridge.nativeCreate(rnd.nextLong() & 0xffffff, ram * GiB, ram * GiB * 6 / 10, cores, low ? 0.6 : 1.0, low);
        check(h != 0, name + ": handle");
        File db = new File(dir, "g_" + name + ".db");
        check(NativeBridge.nativeOpenDb(h, db.getAbsolutePath()), name + ": openDb");
        String llm = NativeBridge.nativeAutoloadModel(h, new File(dir, "models").getAbsolutePath(), cores);
        check(llm != null, name + ": autoload (fallback simbólico)");
        NativeBridge.nativeSetTimeScale(h, 60.0);
        int side = NativeBridge.nativeSide(h);
        check(side > 0, name + ": lado do mundo " + side);
        long t0 = System.nanoTime(); double worst = 0;
        for (int f = 0; f < frames; f++) {
            long q0 = System.nanoTime();
            double dt = 0.25 + (f % 40 == 0 ? 20.0 : 0.0);          // inclui "volta de suspensão" (catch-up grande)
            int ticks = NativeBridge.nativeCatchUp(h, dt, 48);
            check(ticks >= 0, name + ": catchUp>=0 f=" + f);
            String snap = NativeBridge.nativeSnapshotJson(h, 60, 30);
            check(balanced(snap), name + ": snapshot JSON f=" + f);
            check(snap != null && snap.contains("\"populacao\":0,"), name + ": o mundo NÃO tem cidadãos (f=" + f + ")");
            check(snap != null && snap.contains("\"estruturas\":{\"ocas\":0,\"casas\":0,"), name + ": nenhuma estrutura humana (f=" + f + ")");
            if (f % 2 == 0) { float[] l = NativeBridge.nativeMapLayers(h); check(l != null && l.length == side * side * 8, name + ": layers"); 
                if (l != null) for (float v : l) if (!Float.isFinite(v)) { check(false, name + ": layers não finito"); break; } }
            check(balanced(NativeBridge.nativeObserverJson(h, 0.25)), name + ": observer");
            if (f % 4 == 0) { check(balanced(NativeBridge.nativeOmegaJson(h)), name + ": omega"); check(balanced(NativeBridge.nativeCognitionJson(h, 1)), name + ": cognição"); check(balanced(NativeBridge.nativePoseJson(h, 1)), name + ": pose"); }
            if (f % 8 == 0) {
                check(balanced(NativeBridge.nativeThermalSampleHal(h, 38 + rnd.nextInt(20), 30 + rnd.nextInt(15), 25, 1 + rnd.nextInt(8), 5 + rnd.nextInt(95), rnd.nextBoolean(), rnd.nextBoolean(), rnd.nextInt(7), 2.0,
                    rnd.nextBoolean() ? Double.NaN : rnd.nextDouble() * 1.5, 10, "Qualcomm", "SM8650")), name + ": térmico");
            }
            if (f % 32 == 0) check(balanced(NativeBridge.nativeGraphicsPlan(h, rnd.nextInt(7), rnd.nextBoolean(), "qcom", "SM8650", 60 + 60 * rnd.nextInt(3))), name + ": plano gráfico");
            if (f % 16 == 5) NativeBridge.nativeForceEvent(h, rnd.nextInt(27), rnd.nextInt(side), rnd.nextInt(side), 1 + rnd.nextInt(100));
            if (f % 24 == 7) check(balanced(NativeBridge.nativeMicroscope(h, rnd.nextInt(4), rnd.nextInt(side), rnd.nextInt(side), 0, new double[]{40, 400, 5000, 50000}[rnd.nextInt(4)])), name + ": microscópio");
            if (f % 50 == 10) NativeBridge.nativeTrim(h, new int[]{5, 10, 15, 40, 60, 80}[rnd.nextInt(6)]);
            if (f % 60 == 20) NativeBridge.nativeSetTimeScale(h, new double[]{1, 60, 600, 3600}[rnd.nextInt(4)]);
            if (f % 100 == 50) NativeBridge.nativeFlush(h);
            worst = Math.max(worst, (System.nanoTime() - q0) / 1e6);
        }
        NativeBridge.nativeFlush(h);
        double total = (System.nanoTime() - t0) / 1e9;
        System.out.printf("  %s: %d quadros em %.1f s (pior quadro %.0f ms; orçamento do app: 250 ms)%n", name, frames, total, worst);
        NativeBridge.nativeDestroy(h);
        // reabre o mesmo banco: persistência não pode corromper
        long h2 = NativeBridge.nativeCreate(1, ram * GiB, ram * GiB * 6 / 10, cores, 1.0, low);
        check(NativeBridge.nativeOpenDb(h2, db.getAbsolutePath()), name + ": reabertura do banco");
        check(balanced(NativeBridge.nativeSnapshotJson(h2, 10, 10)), name + ": snapshot após reabrir");
        NativeBridge.nativeDestroy(h2);
        // handle destruído/ inválido nunca derruba a JVM
        NativeBridge.nativeDestroy(0L);
    }

    public static void main(String[] a) throws Exception {
        int frames = a.length > 0 ? Integer.parseInt(a[0]) : 400;
        File dir = Files.createTempDirectory("girassol-stress").toFile();
        Random rnd = new Random(12345);
        run("2GB-baixa-RAM", 2, 4, true, frames, rnd, dir);
        run("4GB", 4, 4, false, frames, rnd, dir);
        run("8GB", 8, 4, false, frames, rnd, dir);
        run("12GB", 12, 4, false, frames, rnd, dir);
        // mundo continental pela ponte JNI: JSON coerente, navegação para as 6 regiões, GPU de entrada limita o perfil
        long hc = NativeBridge.nativeCreate(9, 12L << 30, 7L << 30, 4, 1.0, false);
        String cj = NativeBridge.nativeContinentalJson(hc);
        check(balanced(cj) && cj.contains("\"areaKm2\":378000") && cj.contains("\"perfil\":\"12 GB+\""), "continental: JSON e perfil 12 GB+");
        for (int r = 0; r <= 5; r++) check(NativeBridge.nativeContinentalGoto(hc, r), "continental: ir à região " + r);
        NativeBridge.nativeSetGpuRenderer(hc, "Adreno (TM) 619");
        check(NativeBridge.nativeContinentalJson(hc).contains("\"perfil\":\"4 GB\""), "continental: Adreno 619 rebaixa para o perfil 4 GB");
        NativeBridge.nativeSetGpuRenderer(hc, null);
        check(!NativeBridge.nativeContinentalGoto(hc, 99), "continental: região inválida recusada");
        NativeBridge.nativeDestroy(hc);
        System.out.println("HubStressTest: " + checks + " verificacoes, " + fails + " falhas");
        System.exit(fails == 0 ? 0 : 1);
    }
}
