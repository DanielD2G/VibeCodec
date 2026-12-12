package vibe;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;

// All records fit a single datagram reassembly buffer, including baseline IDRs.
final class Vbc {
    static final int HEADER = 16, MAX = 2 * 1024 * 1024;
    static final int IDR = 0, P = 1, HOLD = 2;
    static final int FPS = 165, W = 3040, H = 1904;

    static int validate(ByteBuffer b, int expected) {
        b.order(ByteOrder.LITTLE_ENDIAN);
        int pos = b.position();
        if (b.remaining() < HEADER || b.getInt(pos) != 0x31434256 ||
                b.getInt(pos + 4) != expected) {
            throw new IllegalArgumentException("Missing or unordered VBC1 record");
        }
        int kind = b.getInt(pos + 8);
        int size = b.getInt(pos + 12);
        if (kind < IDR || kind > HOLD || (expected == 0 && kind != IDR) ||
                size < 0 || size > MAX || (size == 0) != (kind == HOLD) ||
                size > b.remaining() - HEADER) {
            throw new IllegalArgumentException("Invalid VBC1 record");
        }
        return size;
    }

    // Find the first picture after NVENC's VPS/SPS/PPS prefix, accepting
    // three- and four-byte Annex B start codes. Called only at startup.
    static int configLength(byte[] data, int start, int length) {
        int mask = 0;
        int zeros = 0;
        for (int i = start; i < start + length - 2; ++i) {
            int v = data[i] & 255;
            if (v == 1 && zeros >= 2) {
                int type = (data[i + 1] >> 1) & 63;
                if (type >= 32 && type <= 34) mask |= 1 << (type - 32);
                if (type < 32) {
                    if (mask != 7 || (type != 19 && type != 20)) break;
                    return i - Math.min(zeros, 3) - start;
                }
            }
            zeros = v == 0 ? zeros + 1 : 0;
        }
        throw new IllegalArgumentException("Missing VPS/SPS/PPS or IDR");
    }
}
