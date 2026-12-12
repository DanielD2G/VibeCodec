package vibe;

import android.media.MediaCodec;
import android.media.MediaFormat;
import android.view.Surface;
import java.io.IOException;
import java.nio.ByteBuffer;

/** Synchronous one-picture path. Use from a video thread, never from the UI. */
public final class VibeDecoder implements AutoCloseable {
    public static final String CODEC = "c2.qti.hevc.decoder.low_latency";
    private final MediaCodec decoder;
    private final MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
    private int firstPrefix;
    public long inputNs, outputNs;
    private static final int TIMEOUT_US = 50000;

    public VibeDecoder(Surface surface, byte[] data, int offset, int bytes) throws IOException {
        firstPrefix = Vbc.configLength(data, offset, bytes);
        MediaFormat format = MediaFormat.createVideoFormat("video/hevc", Vbc.W, Vbc.H);
        ByteBuffer csd=ByteBuffer.allocateDirect(firstPrefix);
        csd.put(data,offset,firstPrefix).flip();
        format.setByteBuffer("csd-0", csd);
        format.setInteger(MediaFormat.KEY_LOW_LATENCY, 1);
        format.setInteger(MediaFormat.KEY_PRIORITY, 0);
        format.setInteger(MediaFormat.KEY_OPERATING_RATE, Short.MAX_VALUE);
        format.setInteger(MediaFormat.KEY_FRAME_RATE, Vbc.FPS);
        format.setInteger(MediaFormat.KEY_MAX_INPUT_SIZE, Vbc.MAX);
        format.setInteger("vendor.qti-ext-dec-low-latency.enable", 1);
        format.setInteger("vendor.qti-ext-dec-picture-order.enable", 1);
        decoder = MediaCodec.createByCodecName(CODEC);
        try {
            if (!decoder.getCodecInfo().isHardwareAccelerated())
                throw new IllegalStateException("Hardware decoder required");
            decoder.configure(format, surface, null, 0);
            decoder.start();
        } catch (RuntimeException e) {
            decoder.release();
            throw e;
        }
    }

    // Caller supplies a validated ordered record. On a gap, restart from an IDR.
    // For a HOLD the previous surface remains visible without a codec submission.
    public void decode(byte[] data, int offset, int length, int kind, long ptsUs, boolean render) {
        if (kind == Vbc.HOLD) return;
        int timeout = firstPrefix == 0 ? TIMEOUT_US : 500000;
        int index = decoder.dequeueInputBuffer(timeout);
        if (index < 0) throw new IllegalStateException("Input timeout");
        ByteBuffer input = decoder.getInputBuffer(index);
        input.clear();
        input.put(data, offset + firstPrefix, length - firstPrefix);
        inputNs = System.nanoTime();
        decoder.queueInputBuffer(index, 0, length - firstPrefix, ptsUs,
                kind == Vbc.IDR ? MediaCodec.BUFFER_FLAG_KEY_FRAME : 0);
        firstPrefix = 0;
        for (int attempt = 0; attempt < 4; ++attempt) {
            int out = decoder.dequeueOutputBuffer(info, timeout);
            if (out == MediaCodec.INFO_TRY_AGAIN_LATER) break;
            if (out == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                MediaFormat format = decoder.getOutputFormat();
                int width = format.getInteger("crop-right", format.getInteger(MediaFormat.KEY_WIDTH) - 1)
                        - format.getInteger("crop-left", 0) + 1;
                int height = format.getInteger("crop-bottom", format.getInteger(MediaFormat.KEY_HEIGHT) - 1)
                        - format.getInteger("crop-top", 0) + 1;
                if (width != Vbc.W || height != Vbc.H)
                    throw new IllegalStateException("Unexpected output dimensions: " + format);
            }
            if (out < 0) continue;
            outputNs = System.nanoTime();
            if (info.presentationTimeUs != ptsUs) throw new IllegalStateException("Unexpected PTS");
            decoder.releaseOutputBuffer(out, render);
            return;
        }
        throw new IllegalStateException("No output for picture at PTS " + ptsUs + " us");
    }

    @Override public void close() {
        decoder.release();
    }
}
