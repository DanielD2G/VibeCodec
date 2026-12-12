package vibe;

import java.nio.ByteBuffer;

/** A validated view into a clip. Data is never copied or owned by the reader. */
public final class RecordReader {
    private final ByteBuffer records;
    private int sequence, offset, kind, size;

    public RecordReader(byte[] data) {
        records = ByteBuffer.wrap(data);
    }

    public boolean next() {
        if (!records.hasRemaining()) return false;
        size = Vbc.validate(records, sequence);
        kind = records.getInt(records.position() + 8);
        offset = records.position() + Vbc.HEADER;
        if (kind == Vbc.IDR) Vbc.configLength(records.array(), offset, size);
        records.position(offset + size);
        sequence++;
        return true;
    }

    public int offset() { return offset; }
    public int kind() { return kind; }
    public int size() { return size; }
}
