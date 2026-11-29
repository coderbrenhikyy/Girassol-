// Projeto Girassol v3.1.0 — teste JVM da ponte JNI (guardas, handles, UTF-8, determinismo, WAL, voz).
package com.girassol.core;

import java.io.File;
import java.nio.file.Files;

public final class HostBridgeTest {
    private static int checks = 0, fails = 0;

    private static void check(boolean ok, String what) {
        checks++;
        if (!ok) { fails++; System.out.println("  FALHA: " + what); }
    }

    private static boolean throwsType(Runnable r, Class<? extends Throwable> t) {
        try { r.run(); return false; } catch (Throwable e) { return t.isInstance(e); }
    }

    public static void main(String[] args) throws Exception {
        final long GiB = 1L << 30;
        // 1. plano de memória: 2/4/8/12/16 GB, sem teto de 4 GB
        long prevUsable = 0;
        for (long g : new long[]{2, 4, 8, 12, 16, 24}) {
            String js = NativeBridge.nativePlanTier(g * GiB, g * GiB * 6 / 10, 4, 1.0, false);
            check(js != null && js.contains("\"tier\""), "planTier " + g);
            long usable = Long.parseLong(js.replaceAll(".*\"usableBytes\":(\\d+).*", "$1"));
            check(usable > prevUsable, "usable cresce com RAM (" + g + " GB)");
            prevUsable = usable;
        }
        check(prevUsable > 4L * GiB, "sem teto artificial de 4 GB");

        // 2. ciclo de vida + determinismo
        long a = NativeBridge.nativeCreate(2026, 4 * GiB, 2 * GiB, 2, 0.5, false);
        long b = NativeBridge.nativeCreate(2026, 4 * GiB, 2 * GiB, 2, 0.5, false);
        check(a > 0 && b > 0 && a != b, "handles distintos");
        int side = NativeBridge.nativeSide(a);
        check(side >= 16, "grade >= 16");
        int popA = NativeBridge.nativeStep(a, 48), popB = NativeBridge.nativeStep(b, 48);
        check(popA == 0 && popB == 0, "mundo novo permanece sem cidadaos");
        check(NativeBridge.nativeStateHash(a) == NativeBridge.nativeStateHash(b), "hash deterministico");

        // 3. snapshot JSON UTF-8 (acentos preservados) e camadas do mapa
        String snap = NativeBridge.nativeSnapshotJson(a, 16, 32);
        check(snap != null && snap.startsWith("{") && snap.endsWith("}"), "snapshot JSON");
        check(snap.contains("\"clima\"") && snap.contains("\"cidadaos\"") && snap.contains("\"fauna\""), "chaves do snapshot");
        float[] layers = NativeBridge.nativeMapLayers(a);
        check(layers != null && layers.length > 0 && layers.length % (side * side) == 0, "camadas do mapa");
        boolean finite = true; for (float f : layers) finite &= Float.isFinite(f);
        check(finite, "camadas finitas");

        // 4. eventos extremos forçados (todos os tipos) e invariantes do retorno
        for (int t = 0; t < 27; t++) check(NativeBridge.nativeForceEvent(a, t, side / 2.0, side / 2.0, 5.0), "forceEvent " + t);
        check(!NativeBridge.nativeForceEvent(a, 999, 0, 0, 1), "tipo invalido rejeitado");
        check(NativeBridge.nativeStep(a, 24) >= 0, "step apos eventos");

        // 5. SQLite WAL
        File db = File.createTempFile("girassol_jni", ".db");
        check(NativeBridge.nativeOpenDb(a, db.getAbsolutePath()), "openDb");
        NativeBridge.nativeStep(a, 48);
        check(new File(db.getAbsolutePath() + "-wal").exists() || db.length() > 0, "arquivo WAL/DB criado");

        // 6. LLM: modelo inexistente => fallback determinístico, sem crash
        check(!NativeBridge.nativeSetLlmModel(a, "/nao/existe/modelo.gguf", 2048, 2), "GGUF ausente => fallback");

        // 7. voz PT-BR: mundo vazio não tem falantes para sintetizar.
        short[] pcm = NativeBridge.nativeSynthesizeVoice(a, 0, "Olá, vamos à oca antes da chuva?", 16000);
        check(pcm == null || pcm.length == 0, "sem cidadão não existe voz gerada");

        // 7b. Lote 2: relógio contínuo, escala de tempo, ficha de cidadão e flush
        NativeBridge.nativeSetTimeScale(a, 3600.0);
        check(NativeBridge.nativeCatchUp(a, 5.0, 100) == 5, "catchUp 5 s x 3600 = 5 h");
        check(NativeBridge.nativeCatchUp(a, 1.0e9, 24) == 24, "catchUp limitado por chamada");
        check(NativeBridge.nativeCatchUp(a, -1.0, 24) == 0, "tempo negativo ignorado");
        check(NativeBridge.nativeCatchUp(a, Double.NaN, 24) == 0, "NaN ignorado");
        NativeBridge.nativeSetTimeScale(a, Double.POSITIVE_INFINITY);
        String snap2 = NativeBridge.nativeSnapshotJson(a, 16, 16);
        check(snap2.contains("\"estruturasLista\"") && snap2.contains("\"resistencia\"") && snap2.contains("\"percepcao\""), "chaves Lote 2 no snapshot");
        check(snap2.contains("\"cidadaos\":[]"), "continua sem povoamento após catchUp");
        check("{}".equals(NativeBridge.nativeCitizenDetail(a, 0)), "sem cidadão não há ficha");
        check("{}".equals(NativeBridge.nativeCitizenDetail(a, -5)), "id negativo => {}");
        check("{}".equals(NativeBridge.nativeCitizenDetail(a, 99999999)), "id inexistente => {}");
        int cid = 0;
        // 7c. Lote 3 — GiraV10OmegaEngine via JNI (aba Mundo)
        String om = NativeBridge.nativeOmegaJson(a);
        check(om != null && om.contains("\"strata\"") && om.contains("\"fire\"") && om.contains("\"economy\"") && om.contains("\"cognition\""), "omegaJson");
        check(NativeBridge.nativeCognitionJson(a, cid).startsWith("{"), "cognitionJson");
        check("{}".equals(NativeBridge.nativeCognitionJson(a, -1)), "cognition id negativo");
        for (int t = 0; t < 4; t++) {
            String mj = NativeBridge.nativeMicroscope(a, t, 2, 2, cid, 400.0);
            check(mj != null && mj.contains("\"org\""), "microscopio tipo " + t);
            check(NativeBridge.nativeMicroscopeStep(a, 0.05).contains("\"org\""), "microscopio passo " + t);
        }
        check(throwsType(() -> NativeBridge.nativeMicroscope(a, 9, 0, 0, 0, 400), IllegalStateException.class), "tipo de amostra invalido");
        check(NativeBridge.nativeMicroscope(a, 0, -50, 9999, -1, Double.NaN) != null, "coordenadas/aumento fora de faixa saneados");
        NativeBridge.nativeSetSilentVigil(a, true);
        check(NativeBridge.nativeSilentVigil(a), "vigilia ligada");
        check(!NativeBridge.nativeForceEvent(a, 0, 1, 1, 1), "vigilia bloqueia manipulacao");
        check(NativeBridge.nativeObserverJson(a, 0.5).contains("\"readOnly\":true"), "observador somente leitura");
        NativeBridge.nativeSetSilentVigil(a, false);
        check(!NativeBridge.nativeSilentVigil(a), "vigilia desligada");
        NativeBridge.nativeSetCamera(a, 1, Double.NaN, Double.POSITIVE_INFINITY, cid);
        check(NativeBridge.nativeObserverJson(a, 0.1).contains("\"readOnly\":false"), "camera seguir");
        short[] amb = NativeBridge.nativeAudioRender(a, 2048, 32000);
        check(amb != null && amb.length == 4096, "audio procedural estereo");
        check(NativeBridge.nativeAudioRender(a, 1 << 30, 48000).length == 2 * 96000, "audio limitado a 2 s");
        check(NativeBridge.nativePoseJson(a, cid).startsWith("{"), "pose FABRIK");
        String gp = NativeBridge.nativeGraphicsPlan(a, 0, false, "qcom", "SM8650", 120);
        check(gp != null && gp.startsWith("{"), "plano grafico");
        check(NativeBridge.nativeGraphicsPlan(a, 99, true, null, null, 9999) != null, "plano grafico com nulos/faixas");
        check(NativeBridge.nativeThermalSample(a, 41, 35, 25, 3, 70, false, false, 2, 1).contains("fidelity"), "amostra termica");
        check(NativeBridge.nativeThermalSample(a, Double.NaN, Double.NaN, Double.NaN, -5, 500, true, true, -3, 0) != null, "termica saneada");
        check(NativeBridge.nativeMbv1Evaluate(a, "lora-x", "base", 2, 8, 1L << 20, 100, 30, 0.1, 50, 0.2, 10).contains("\"promoted\":false"), "MB-v1 rejeita FP alto");
        check(throwsType(() -> NativeBridge.nativeMbv1Evaluate(a, "y", null, 1, 8, 1, 10, 20, 0, 0, 0, 10), IllegalArgumentException.class), "MB-v1 contagens invalidas");
        check(throwsType(() -> NativeBridge.nativeMbv1Evaluate(a, null, null, 1, 8, 1, 10, 1, 0, 0, 0, 10), NullPointerException.class), "MB-v1 id nulo");
        // Fechamento do Lote 3 — B: Thermal HAL com fallback RC
        String hal = NativeBridge.nativeThermalSampleHal(a, 41, 35, 25, 3, 70, false, false, 1, 1, 0.85, 10, "QTI", "SM8650");
        check(hal != null && hal.contains("\"thermalSource\":\"hal\"") && hal.contains("Snapdragon"), "HAL headroom usado (Snapdragon)");
        String rc = NativeBridge.nativeThermalSampleHal(a, 41, 35, 25, 3, 70, false, false, 1, 1, Double.NaN, 10, null, null);
        check(rc != null && rc.contains("\"thermalSource\":\"rc\""), "HAL NaN cai no modelo RC");
        check(NativeBridge.nativeThermalSampleHal(a, 41, 35, 25, 3, 70, false, false, 1, 1, 0.5, 10, "Mediatek", "MT6989").contains("MediaTek"), "fornecedor MediaTek");
        check(NativeBridge.nativeThermalSampleHal(a, 41, 35, 25, 3, 70, false, false, 1, 1, 0.5, 10, "Samsung", "s5e9945").contains("Exynos"), "fornecedor Exynos");
        // D: portão sequencial MB-v1 (e-process)
        byte[] bad = new byte[1200]; java.util.Arrays.fill(bad, (byte) 1);
        String seq = NativeBridge.nativeMbv1EvaluateSequential(a, "lora-ruim", "base", 2, 8, 1L << 20, bad, 0.1, 50, 0.2, 10);
        check(seq != null && seq.contains("\"promoted\":false") && seq.contains("\"sequential\":true"), "sequencial rejeita LoRA ruim");
        int pu = Integer.parseInt(seq.replaceAll("(?s).*\"probesUsed\":(\\d+).*", "$1"));
        check(pu >= 30 && pu <= 60, "descartada entre 30 e 60 sondas (" + pu + ")");
        check(throwsType(() -> NativeBridge.nativeMbv1EvaluateSequential(a, "z", null, 1, 8, 1, new byte[]{0, 2}, 0, 0, 0, 10), IllegalArgumentException.class), "sonda fora de {0,1}");
        check(throwsType(() -> NativeBridge.nativeMbv1EvaluateSequential(a, "z", null, 1, 8, 1, null, 0, 0, 0, 10), NullPointerException.class), "sondas nulas");
        // A: modelo GGUF externo; diretório vazio ⇒ fallback simbólico
        File md = Files.createTempDirectory("girassol_models").toFile();
        String al = NativeBridge.nativeAutoloadModel(a, md.getAbsolutePath(), 2);
        check(al != null && al.contains("simbolico"), "autoload sem gguf => simbolico");
        check(throwsType(() -> NativeBridge.nativeAutoloadModel(a, null, 2), NullPointerException.class), "autoload dir nulo");
        md.delete();
        String bi = NativeBridge.nativeBuildInfo();
        check(bi != null && bi.contains("llama") && bi.contains("filament"), "build info");
        File tlv = File.createTempFile("girassol_jni", ".tlv");
        long h0 = NativeBridge.nativeStateHash(a);
        check(NativeBridge.nativeTlvSave(a, tlv.getAbsolutePath()), "TLV salvar");
        NativeBridge.nativeStep(a, 5);
        check(NativeBridge.nativeTlvLoad(a, tlv.getAbsolutePath()), "TLV carregar");
        check(NativeBridge.nativeStateHash(a) == h0, "TLV restaura estado exato");
        byte[] raw = Files.readAllBytes(tlv.toPath()); raw[raw.length / 2] ^= 0x20; Files.write(tlv.toPath(), raw);
        check(!NativeBridge.nativeTlvLoad(a, tlv.getAbsolutePath()), "TLV corrompido rejeitado (CRC32)");
        check(NativeBridge.nativeStateHash(a) == h0, "estado intacto apos rejeicao");
        check(NativeBridge.nativeTlvSize(a) > 16, "TLV tamanho");
        check(throwsType(() -> NativeBridge.nativeTlvSave(a, null), NullPointerException.class), "TLV path nulo");
        check(throwsType(() -> NativeBridge.nativeOmegaJson(424242L), IllegalArgumentException.class), "omega handle invalido");
        Files.deleteIfExists(tlv.toPath());
        NativeBridge.nativeFlush(a);
        check(throwsType(() -> NativeBridge.nativeFlush(987654321L), IllegalArgumentException.class), "flush com handle invalido");

        // 8. guardas: nulls, handles inválidos, uso após destroy
        check(throwsType(() -> NativeBridge.nativeOpenDb(a, null), NullPointerException.class), "path nulo => NPE");
        check(NativeBridge.nativeSynthesizeVoice(a, 0, null, 16000) == null, "texto nulo => null");
        check(throwsType(() -> NativeBridge.nativeStep(123456789L, 1), IllegalArgumentException.class), "handle invalido");
        NativeBridge.nativeTrim(a, 15);
        NativeBridge.nativeDestroy(b);
        check(throwsType(() -> NativeBridge.nativeStep(b, 1), IllegalArgumentException.class), "uso apos destroy");
        NativeBridge.nativeDestroy(b);   // destruir duas vezes é inofensivo
        NativeBridge.nativeDestroy(a);
        Files.deleteIfExists(db.toPath());
        new File(db.getAbsolutePath() + "-wal").delete();
        new File(db.getAbsolutePath() + "-shm").delete();

        System.out.println("HostBridgeTest: " + checks + " verificacoes, " + fails + " falhas");
        System.exit(fails == 0 ? 0 : 1);
    }
}
