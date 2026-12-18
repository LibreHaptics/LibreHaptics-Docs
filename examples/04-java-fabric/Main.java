// Przykład 04 — Java 17 + projekcja Minecraft (RH Y-up, yaw=0 -> +Z Południe) -> TCS
// Tryby: --self-test | --demo | --parity-hex
// Licencja: MIT OR Apache-2.0

import org.librehaptics.sdk.LhClient;

import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;

public final class Main {

    /**
     * Projekcja współrzędnych Minecrafta (RH Y-up, yaw=0° -> +Z Południe, yaw=+90° -> -X Zachód)
     * na czysty cylinder torsu TCS (X: -L/+R, Y: -dół/+góra, Z: -plecy/+klatka).
     */
    static float[] projectMinecraftToTcs(double dx, double dy, double dz, float yawDeg) {
        double rad = Math.toRadians(yawDeg);
        double sin = Math.sin(rad);
        double cos = Math.cos(rad);
        // fwd = (-sin, 0, cos), right = fwd x up = (-cos, 0, -sin)
        double localFwd   = -dx * sin + dz * cos;
        double localRight = -dx * cos - dz * sin;
        double len = Math.hypot(localFwd, localRight);

        float ux = (len > 1e-4) ? (float) (localRight / len) : 0.0f;
        float uz = (len > 1e-4) ? (float) (localFwd   / len) : 1.0f;
        float ty = (float) Math.max(-0.85, Math.min(0.85, dy / 0.35));
        return new float[]{ ux, ty, uz };
    }

    private static byte[] buildParityBytes() {
        ByteBuffer buf = ByteBuffer.allocate(64).order(ByteOrder.LITTLE_ENDIAN);
        LhClient.writeParametric(
                buf, 0, 0L, 42,
                LhClient.BUS_CRITICAL_IMPACT,
                LhClient.ZONE_TORSO,
                LhClient.FLAG_ACTIVE_BRAKING | LhClient.FLAG_PREFER_EMS,
                0.0f, 0.5f, 1.0f, 0.25f,
                1.0f, 0.75f, 128.0f, -64.0f, 120.0f,
                LhClient.WAVE_SINE,
                LhClient.fnv1a32("Flashlight"));
        return buf.array();
    }

    private static int runSelfTest() throws Exception {
        // 1. Wektory kontrolne FNV-1a
        if (LhClient.fnv1a32(null) != 0 || LhClient.fnv1a32("") != 0) return 10;
        if (LhClient.fnv1a32("Flashlight") != 0xE7060113) return 11;
        if (LhClient.fnv1a32("Shotgun2x")  != 0x850757E7) return 12;

        // 2. Projekcja Minecraft: yaw = 0° (Południe = +Z, prawo = Zachód = -X!)
        float[] front = projectMinecraftToTcs(0, 0, 5, 0f);
        float[] back  = projectMinecraftToTcs(0, 0, -5, 0f);
        float[] right = projectMinecraftToTcs(-5, 0, 0, 0f);
        float[] left  = projectMinecraftToTcs(5, 0, 0, 0f);
        if (Math.abs(front[2] - 1.0f) > 0.01f || Math.abs(back[2] + 1.0f) > 0.01f) return 20;
        if (Math.abs(right[0] - 1.0f) > 0.01f || Math.abs(left[0] + 1.0f) > 0.01f) return 21;

        // yaw = 90° (Zachód = -X, prawo = Północ = -Z!)
        float[] right90 = projectMinecraftToTcs(0, 0, -5, 90f);
        if (Math.abs(right90[0] - 1.0f) > 0.01f || Math.abs(right90[2]) > 0.01f) return 22;

        // 3. Loopback UDP
        try (DatagramSocket rx = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"))) {
            rx.setSoTimeout(1000);
            int port = rx.getLocalPort();
            byte[] raw = new byte[256];
            DatagramPacket dp = new DatagramPacket(raw, raw.length);

            try (LhClient lh = new LhClient("127.0.0.1", port)) {
                if (!lh.sendSetActiveGame("mod-Minecraft")) return 30;
                rx.receive(dp);
                if (dp.getLength() != 64 || raw[0x0D] != LhClient.PAYLOAD_CONTROL) return 31;

                // Blok tarczą (batch 2-pakietowy: lewe ramię EMS + lewa klatka wibro)
                int shieldHash = LhClient.fnv1a32("ShieldBlock");
                lh.beginBatch();
                lh.addParametric(LhClient.BUS_WEAPON_RECOIL, LhClient.ZONE_ARM_LEFT,
                        LhClient.FLAG_ACTIVE_BRAKING | LhClient.FLAG_PREFER_EMS,
                        -1.40f, 0.35f, 0.25f, 0.35f,
                        0.88f, 0.96f, 125f, -45f, 90f, LhClient.WAVE_SQUARE, shieldHash);
                lh.addParametric(LhClient.BUS_WEAPON_RECOIL, LhClient.ZONE_TORSO,
                        LhClient.FLAG_SUPPRESS_EMS,
                        -0.45f, 0.45f, 0.90f, 0.55f,
                        0.65f, 0.80f, 80f, -25f, 110f, LhClient.WAVE_SINE, shieldHash);
                if (!lh.flushBatch()) return 32;
                rx.receive(dp);
                if (dp.getLength() != 128) return 33;

                // Zatrzymanie efektu naciągu łuku
                if (!lh.sendStopByHash(LhClient.fnv1a32("BowDraw"))) return 34;
                rx.receive(dp);
                if (dp.getLength() != 64 || raw[0x24] != LhClient.CONTROL_STOP_BY_HASH) return 35;
            }
            System.out.println("[OK] Java 17 self-test PASSED (ABI=64B, Minecraft RH Y-up, batch=128B, port=" + port + ")");
        }
        return 0;
    }

    public static void main(String[] args) throws Exception {
        if (args.length > 0 && "--parity-hex".equals(args[0])) {
            byte[] b = buildParityBytes();
            StringBuilder sb = new StringBuilder(128);
            for (byte x : b) sb.append(String.format("%02x", x & 0xFF));
            System.out.println(sb);
            return;
        }
        if (args.length > 0 && "--self-test".equals(args[0])) {
            System.exit(runSelfTest());
        }

        String host = args.length > 1 ? args[1] : LhClient.DEFAULT_HOST;
        int port = args.length > 2 ? Integer.parseInt(args[2]) : LhClient.DEFAULT_PORT;
        try (LhClient lh = new LhClient(host, port)) {
            lh.sendSetActiveGame("mod-Minecraft");
            float[] tcs = projectMinecraftToTcs(-3.0, 0.1, 4.0, 0f);
            lh.sendParametric(LhClient.BUS_CRITICAL_IMPACT, LhClient.ZONE_TORSO,
                    LhClient.FLAG_ACTIVE_BRAKING | LhClient.FLAG_PREFER_EMS,
                    tcs[0], tcs[1], tcs[2], 0.42f,
                    0.85f, 0.90f, 130f, -45f, 115f, LhClient.WAVE_SINE,
                    LhClient.fnv1a32("DamageProjectile"));
            System.out.println("[Java demo] Wyslano " + lh.getPacketsSent() + " pakietow na " + host + ":" + port);
        }
    }
}
