import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.file.Files;
import java.nio.file.Path;

public final class Hello {
    private static boolean connects(String ip, int port) {
        try (Socket socket = new Socket()) {
            socket.connect(new InetSocketAddress(ip, port), 700);
            return true;
        } catch (java.io.IOException denied) {
            return false;
        }
    }

    public static void main(String[] args) throws Exception {
        String uid = System.getenv("FBA_SAMPLE_UID");
        if (uid == null || uid.equals("0") || !"1".equals(System.getenv("FBA_SAMPLE_JAILED")))
            throw new IllegalStateException("ordinary jailed launcher required");
        if (Files.exists(Path.of("/dev/pf")) || Files.exists(Path.of("/tmp/fba-language-host-canary")))
            throw new IllegalStateException("host path exposed");
        Path counter = Path.of("counter");
        int count = Files.exists(counter) ? Integer.parseInt(Files.readString(counter).trim()) : 0;
        if (count < 0) throw new IllegalStateException("invalid counter");
        count = Math.addExact(count, 1);
        Files.writeString(counter, count + "\n");
        int tcp = connects("1.1.1.1", 443) ? 1 : 0;
        if (connects("10.253.0.1", 22) || connects("169.254.169.254", 80))
            throw new IllegalStateException("private network exposed");
        String network = System.getenv("FBA_NETWORK");
        if (network == null) throw new IllegalStateException("FBA permission environment missing");
        System.out.printf("language=Java uid=%s jailed=1 network=%s tcp=%d private=denied counter=%d%n",
            uid, network, tcp, count);
    }
}
