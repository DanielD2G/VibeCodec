package vibe;

import android.graphics.SurfaceTexture;
import android.os.Build;
import android.view.Surface;
import java.io.File;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.Locale;
import java.util.concurrent.locks.LockSupport;

/** Headless decode benchmark. No app, display, network, or settings changes. */
public final class Tablet {
    static final int MAX_TICKS = 256;

    private static double percentile(long[] sorted, int n, int percent) {
        return sorted[(n * percent + 99) / 100 - 1] / 1e6;
    }

    public static void main(String[] args) throws Exception {
        File file = new File(args[0]);
        int seconds = Integer.parseInt(args[1]);
        if (seconds < 1 || seconds > 600 || file.length() > 96 * 1024 * 1024)
            throw new IllegalArgumentException("Invalid benchmark size");
        byte[] data = Files.readAllBytes(file.toPath());
        RecordReader reader = new RecordReader(data);
        int[] positions = new int[MAX_TICKS], sizes = new int[MAX_TICKS], kinds = new int[MAX_TICKS];
        int count = 0;
        while (reader.next()) {
            if (count == MAX_TICKS) throw new IllegalArgumentException("Clip too long");
            sizes[count] = reader.size();
            kinds[count] = reader.kind();
            positions[count] = reader.offset();
            count++;
        }
        if (count == 0) throw new IllegalArgumentException("Empty clip");
        int ticks = seconds * Vbc.FPS;
        long[] latency = new long[ticks], total = new long[ticks];
        SurfaceTexture sink = new SurfaceTexture(false);
        Surface surface = new Surface(sink);
        try (VibeDecoder codec = new VibeDecoder(surface, data, positions[0], sizes[0])) {
            int samples = 0, late = 0;
            long start = 0;
            // Pre-roll one complete clip, then measure at nominal wall-clock rate.
            for (int tick = -count; tick < ticks; ++tick) {
                int i = (tick + count) % count;
                if (tick == 0) start = System.nanoTime();
                if (tick >= 0) {
                    long target = start + tick * 1000000000L / Vbc.FPS;
                    long left;
                    while ((left = target - System.nanoTime()) > 0) LockSupport.parkNanos(left);
                }
                long before = System.nanoTime();
                codec.decode(data, positions[i], sizes[i], kinds[i],
                        (tick + count) * 1000000L / Vbc.FPS, false);
                if (tick < 0) continue;
                total[tick] = System.nanoTime() - before;
                if (kinds[i] != Vbc.HOLD) latency[samples++] = codec.outputNs - codec.inputNs;
                if (System.nanoTime() > start + (tick + 1) * 1000000000L / Vbc.FPS) late++;
            }
            Arrays.sort(latency, 0, samples);
            Arrays.sort(total);
            System.out.printf(Locale.ROOT,
                "model=%s codec=%s ticks=%d decoded=%d hold=%d late=%d " +
                "queue_to_output_ms p50=%.3f p95=%.3f p99=%.3f " +
                "service_all_ticks_ms p50=%.3f p95=%.3f p99=%.3f%n",
                Build.MODEL, VibeDecoder.CODEC, ticks, samples, ticks - samples, late,
                percentile(latency, samples, 50), percentile(latency, samples, 95),
                percentile(latency, samples, 99), percentile(total, ticks, 50),
                percentile(total, ticks, 95), percentile(total, ticks, 99));
        } finally {
            surface.release();
            sink.release();
        }
    }
}
