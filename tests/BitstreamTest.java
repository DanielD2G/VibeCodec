import java.nio.file.Files;
import java.nio.file.Path;
import vibe.RecordReader;

public class BitstreamTest {
    public static void main(String[] args) throws Exception {
        for (String path : args) {
            byte[] data = Files.readAllBytes(Path.of(path));
            RecordReader reader = new RecordReader(data);
            int count = 0, holds = 0;
            while (reader.next()) {
                if (reader.kind() == 2) holds++;
                count++;
            }
            if (count == 0) throw new AssertionError();
            System.out.println(path + " ticks=" + count + " holds=" + holds);
        }
    }
}
