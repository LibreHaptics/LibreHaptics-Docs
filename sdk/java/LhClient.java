// LibreHaptics - single-file, thread-safe, non-blocking UDP client (ABI v1.1+, Java 17+)
// Zero external dependencies, ByteOrder.LITTLE_ENDIAN, preallocated direct ByteBuffers.
// Ideal for Minecraft Fabric (QuestCraft / Vivecraft) and JVM/Android applications.
// License: MIT OR Apache-2.0

package org.librehaptics.sdk;

import java.io.Closeable;
import java.net.InetSocketAddress;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.DatagramChannel;
import java.nio.charset.StandardCharsets;

public final class LhClient implements Closeable {

    public static final String DEFAULT_HOST      = "127.0.0.1";
    public static final int    DEFAULT_PORT      = 19800;
    public static final int    PACKET_SIZE_BYTES = 64;
    public static final int    MAX_BATCH_PACKETS = 8;
    public static final int    MAX_GAME_ID_BYTES = 24;

    // LH_BusID (offset 0x0C)
    public static final int BUS_CRITICAL_IMPACT = 0;
    public static final int BUS_WEAPON_RECOIL   = 1;
    public static final int BUS_ENVIRONMENT     = 2;
    public static final int BUS_PLAYER_VITALS   = 3;
    public static final int BUS_UI_FEEDBACK     = 4;

    // LH_PayloadType (offset 0x0D)
    public static final int PAYLOAD_PARAMETRIC = 0;
    public static final int PAYLOAD_PCM_STREAM = 1;
    public static final int PAYLOAD_LEGACY     = 2;
    public static final int PAYLOAD_CONTROL    = 3;

    // LH_ControlOp (offset 0x24 for PAYLOAD_CONTROL)
    public static final int CONTROL_NONE            = 0;
    public static final int CONTROL_SET_ACTIVE_GAME = 1;
    public static final int CONTROL_STOP_BY_HASH    = 2;

    // LH_ZoneHint (offset 0x0E)
    public static final int ZONE_TORSO      = 0;
    public static final int ZONE_HEAD       = 1;
    public static final int ZONE_ARM_LEFT   = 2;
    public static final int ZONE_ARM_RIGHT  = 3;
    public static final int ZONE_HAND_LEFT  = 4;
    public static final int ZONE_HAND_RIGHT = 5;
    public static final int ZONE_FEET       = 6;

    // LH_WaveShape (offset 0x38)
    public static final int WAVE_SINE     = 0;
    public static final int WAVE_TRIANGLE = 1;
    public static final int WAVE_SQUARE   = 2;
    public static final int WAVE_NOISE    = 3;
    public static final int WAVE_IMPULSE  = 4;

    // LH_Flags (offset 0x10, uint16 bitmask)
    public static final int FLAG_NONE            = 0;
    public static final int FLAG_ACTIVE_BRAKING  = 1 << 0; // 0x0001
    public static final int FLAG_BYPASS_LIMITER  = 1 << 1; // 0x0002
    public static final int FLAG_PENETRATION     = 1 << 2; // 0x0004
    public static final int FLAG_HEADSHOT        = 1 << 3; // 0x0008
    public static final int FLAG_PREFER_EMS      = 1 << 4; // 0x0010
    public static final int FLAG_SUPPRESS_EMS    = 1 << 5; // 0x0020
    public static final int FLAG_REPLACE_BY_HASH = 1 << 6; // 0x0040
    public static final int FLAG_STOP_BY_HASH    = 1 << 7; // 0x0080
    public static final int FLAG_SUSTAINED       = 1 << 8; // 0x0100
    public static final int FLAG_SUPPRESS_VIBRO  = 1 << 9; // 0x0200

    private static final int FNV_OFFSET_BASIS = 0x811C9DC5; // 2166136261u
    private static final int FNV_PRIME        = 0x01000193; // 16777619u

    private final Object sendLock = new Object();
    private final InetSocketAddress destination;
    private final ByteBuffer batchBuffer;
    private final ByteBuffer singleBuffer;
    private DatagramChannel channel;
    private int batchCount = 0;
    private int nextSeq = 1;
    private long packetsSent = 0;
    private long sendErrors = 0;
    private boolean closed = false;

    public LhClient() {
        this(DEFAULT_HOST, DEFAULT_PORT);
    }

    public LhClient(String host, int port) {
        String h = (host == null || host.isBlank()) ? DEFAULT_HOST : host.trim();
        if (h.equalsIgnoreCase("localhost")) {
            h = DEFAULT_HOST;
        }
        int p = (port > 0 && port <= 65535) ? port : DEFAULT_PORT;
        this.destination = new InetSocketAddress(h, p);
        this.batchBuffer = ByteBuffer.allocateDirect(PACKET_SIZE_BYTES * MAX_BATCH_PACKETS)
                .order(ByteOrder.LITTLE_ENDIAN);
        this.singleBuffer = ByteBuffer.allocateDirect(PACKET_SIZE_BYTES)
                .order(ByteOrder.LITTLE_ENDIAN);
        try {
            DatagramChannel ch = DatagramChannel.open();
            ch.configureBlocking(false);
            this.channel = ch;
        } catch (Exception ignored) {
            this.channel = null;
        }
    }

    /**
     * Canonical 32-bit FNV-1a hash (UTF-8, ASCII A..Z -> a..z).
     * Test vectors: "Flashlight" -> 0xE7060113, "Shotgun2x" -> 0x850757E7, "" -> 0.
     * Returns signed int (in Java compare via Integer.toUnsignedString / hex 0xE7060113).
     */
    public static int fnv1a32(String effectId) {
        if (effectId == null || effectId.isEmpty()) return 0;
        byte[] utf8 = effectId.getBytes(StandardCharsets.UTF_8);
        int hash = FNV_OFFSET_BASIS;
        for (byte raw : utf8) {
            int c = raw & 0xFF;
            if (c >= 'A' && c <= 'Z') {
                c += 32;
            }
            hash ^= c;
            hash *= FNV_PRIME;
        }
        return hash;
    }

    /** Writes a single 64-byte Parametric packet (C.1, strips FLAG_PENETRATION) in a Little-Endian buffer. */
    public static void writeParametric(
            ByteBuffer buf, int baseOffset,
            long targetDisplayTimeNs, int sequenceId,
            int busId, int zoneHint, int flags,
            float x, float y, float z, float spreadRadius,
            float energy, float attackSharpness,
            float baseFreqHz, float freqGlideHz, float decayMs,
            int waveShape, int effectHash) {
        int safeFlags = flags & ~FLAG_PENETRATION;
        zeroSlice(buf, baseOffset, PACKET_SIZE_BYTES);
        buf.putLong(baseOffset + 0x00, targetDisplayTimeNs);
        buf.putInt(baseOffset + 0x08, sequenceId);
        buf.put(baseOffset + 0x0C, (byte) busId);
        buf.put(baseOffset + 0x0D, (byte) PAYLOAD_PARAMETRIC);
        buf.put(baseOffset + 0x0E, (byte) zoneHint);
        buf.put(baseOffset + 0x0F, (byte) 0);
        buf.putShort(baseOffset + 0x10, (short) (safeFlags & 0xFFFF));
        buf.putShort(baseOffset + 0x12, (short) 0);
        buf.putFloat(baseOffset + 0x14, Float.isFinite(x) ? x : 0.0f);
        buf.putFloat(baseOffset + 0x18, Float.isFinite(y) ? y : 0.0f);
        buf.putFloat(baseOffset + 0x1C, Float.isFinite(z) ? z : 1.0f);
        buf.putFloat(baseOffset + 0x20, clampFinite(spreadRadius, 0.01f, 2.50f, 0.25f));
        buf.putFloat(baseOffset + 0x24, clampFinite(energy, 0.0f, 2.0f, 0.0f));
        buf.putFloat(baseOffset + 0x28, clampFinite(attackSharpness, 0.0f, 1.0f, 0.5f));
        buf.putFloat(baseOffset + 0x2C, clampFinite(baseFreqHz, 5.0f, 500.0f, 120.0f));
        buf.putFloat(baseOffset + 0x30, clampFinite(freqGlideHz, -450.0f, 450.0f, 0.0f));
        buf.putFloat(baseOffset + 0x34, clampFinite(decayMs, 1.0f, 10000.0f, 95.0f));
        buf.put(baseOffset + 0x38, (byte) waveShape);
        buf.putInt(baseOffset + 0x3C, effectHash);
    }

    /**
     * Writes a single 64-byte C.2 Ballistic Trajectory (Penetration) packet matching LH_EventPacket.CreatePenetration.
     * Sets FLAG_PENETRATION, normalizes exitDir, and leaves bytes 0x38..0x3F strictly 0.
     */
    public static void writePenetration(
            ByteBuffer buf, int baseOffset,
            long targetDisplayTimeNs, int sequenceId,
            int busId, int zoneHint, int flags,
            float entryX, float entryY, float entryZ,
            float exitDirX, float exitDirY, float exitDirZ,
            float penetrationDepth, float exitEnergy, float spreadRadius) {
        float safeX = Float.isFinite(entryX) ? entryX : 0.0f;
        float safeY = Float.isFinite(entryY) ? entryY : 0.0f;
        float safeZ = Float.isFinite(entryZ) ? entryZ : 1.0f;

        float nx = 0.0f;
        float ny = 0.0f;
        float nz = (safeZ < 0.0f) ? 1.0f : -1.0f;
        if (Float.isFinite(exitDirX) && Float.isFinite(exitDirY) && Float.isFinite(exitDirZ)) {
            float lenSq = exitDirX * exitDirX + exitDirY * exitDirY + exitDirZ * exitDirZ;
            if (Float.isFinite(lenSq) && lenSq > 1e-6f) {
                float len = (float) Math.sqrt(lenSq);
                nx = exitDirX / len;
                ny = exitDirY / len;
                nz = exitDirZ / len;
            }
        }

        zeroSlice(buf, baseOffset, PACKET_SIZE_BYTES);
        buf.putLong(baseOffset + 0x00, targetDisplayTimeNs);
        buf.putInt(baseOffset + 0x08, sequenceId);
        buf.put(baseOffset + 0x0C, (byte) busId);
        buf.put(baseOffset + 0x0D, (byte) PAYLOAD_PARAMETRIC);
        buf.put(baseOffset + 0x0E, (byte) zoneHint);
        buf.put(baseOffset + 0x0F, (byte) 0);
        buf.putShort(baseOffset + 0x10, (short) ((flags | FLAG_PENETRATION) & 0xFFFF));
        buf.putShort(baseOffset + 0x12, (short) 0);
        buf.putFloat(baseOffset + 0x14, safeX);
        buf.putFloat(baseOffset + 0x18, safeY);
        buf.putFloat(baseOffset + 0x1C, safeZ);
        buf.putFloat(baseOffset + 0x20, clampFinite(spreadRadius, 0.01f, 2.50f, 0.16f));
        buf.putFloat(baseOffset + 0x24, nx);
        buf.putFloat(baseOffset + 0x28, ny);
        buf.putFloat(baseOffset + 0x2C, nz);
        buf.putFloat(baseOffset + 0x30, clampFinite(penetrationDepth, 0.0f, 1.0f, 0.0f));
        buf.putFloat(baseOffset + 0x34, clampFinite(exitEnergy, 0.0f, 2.0f, 0.0f));
        // Bytes 0x38..0x3F remain strictly 0 (already cleared by zeroSlice)
    }

    /** Writes a 64-byte Control.SetActiveGame frame (max 24 UTF-8 bytes). */
    public static void writeSetActiveGame(ByteBuffer buf, int baseOffset, String gameId) {
        zeroSlice(buf, baseOffset, PACKET_SIZE_BYTES);
        buf.put(baseOffset + 0x0D, (byte) PAYLOAD_CONTROL);
        buf.put(baseOffset + 0x24, (byte) CONTROL_SET_ACTIVE_GAME);
        if (gameId != null && !gameId.isBlank()) {
            byte[] utf8 = gameId.trim().getBytes(StandardCharsets.UTF_8);
            int len = Math.min(utf8.length, MAX_GAME_ID_BYTES);
            for (int i = 0; i < len; i++) {
                buf.put(baseOffset + 0x28 + i, utf8[i]);
            }
        }
    }

    /** Writes a 64-byte Control.StopByHash frame (canonical ABI v1.1+). */
    public static void writeStopByHash(ByteBuffer buf, int baseOffset, int effectHash) {
        writeStopByHash(buf, baseOffset, effectHash, true);
    }

    /** Writes a 64-byte StopByHash frame (asControl = true for Control frame, false for Parametric flag fallback). */
    public static void writeStopByHash(ByteBuffer buf, int baseOffset, int effectHash, boolean asControl) {
        zeroSlice(buf, baseOffset, PACKET_SIZE_BYTES);
        if (asControl) {
            buf.put(baseOffset + 0x0D, (byte) PAYLOAD_CONTROL);
            buf.put(baseOffset + 0x24, (byte) CONTROL_STOP_BY_HASH);
        } else {
            buf.put(baseOffset + 0x0D, (byte) PAYLOAD_PARAMETRIC);
            buf.putShort(baseOffset + 0x10, (short) FLAG_STOP_BY_HASH);
        }
        buf.putInt(baseOffset + 0x3C, effectHash);
    }

    /** Starts a new batch (zero allocations). */
    public void beginBatch() {
        synchronized (sendLock) {
            batchCount = 0;
            batchBuffer.clear();
        }
    }

    /** Appends a Parametric packet to the current batch (up to MAX_BATCH_PACKETS = 8). */
    public boolean addParametric(
            int busId, int zoneHint, int flags,
            float x, float y, float z, float spreadRadius,
            float energy, float attackSharpness,
            float baseFreqHz, float freqGlideHz, float decayMs,
            int waveShape, int effectHash) {
        return addParametric(0L, busId, zoneHint, flags, x, y, z, spreadRadius,
                energy, attackSharpness, baseFreqHz, freqGlideHz, decayMs, waveShape, effectHash);
    }

    /** Appends a Parametric packet with explicit targetDisplayTimeNs to the current batch. */
    public boolean addParametric(
            long targetDisplayTimeNs,
            int busId, int zoneHint, int flags,
            float x, float y, float z, float spreadRadius,
            float energy, float attackSharpness,
            float baseFreqHz, float freqGlideHz, float decayMs,
            int waveShape, int effectHash) {
        synchronized (sendLock) {
            if (batchCount >= MAX_BATCH_PACKETS) return false;
            int baseOffset = batchCount * PACKET_SIZE_BYTES;
            writeParametric(batchBuffer, baseOffset, targetDisplayTimeNs, allocSeqLocked(),
                    busId, zoneHint, flags, x, y, z, spreadRadius,
                    energy, attackSharpness, baseFreqHz, freqGlideHz, decayMs,
                    waveShape, effectHash);
            batchCount++;
            return true;
        }
    }

    /** Appends a C.2 Ballistic Trajectory (Penetration) packet to the current batch. */
    public boolean addPenetration(
            int busId, int zoneHint, int flags,
            float entryX, float entryY, float entryZ,
            float exitDirX, float exitDirY, float exitDirZ,
            float penetrationDepth, float exitEnergy, float spreadRadius) {
        synchronized (sendLock) {
            if (batchCount >= MAX_BATCH_PACKETS) return false;
            int baseOffset = batchCount * PACKET_SIZE_BYTES;
            writePenetration(batchBuffer, baseOffset, 0L, allocSeqLocked(),
                    busId, zoneHint, flags, entryX, entryY, entryZ,
                    exitDirX, exitDirY, exitDirZ, penetrationDepth, exitEnergy, spreadRadius);
            batchCount++;
            return true;
        }
    }

    /** Sends the queued batch with a single non-blocking send() call. */
    public boolean flushBatch() {
        synchronized (sendLock) {
            int count = batchCount;
            batchCount = 0;
            if (count <= 0) return false;
            return sendBufferLocked(batchBuffer, count);
        }
    }

    /** Sends a single Parametric packet without disturbing any uncommitted batch. */
    public boolean sendParametric(
            int busId, int zoneHint, int flags,
            float x, float y, float z, float spreadRadius,
            float energy, float attackSharpness,
            float baseFreqHz, float freqGlideHz, float decayMs,
            int waveShape, int effectHash) {
        synchronized (sendLock) {
            writeParametric(singleBuffer, 0, 0L, allocSeqLocked(),
                    busId, zoneHint, flags, x, y, z, spreadRadius,
                    energy, attackSharpness, baseFreqHz, freqGlideHz, decayMs,
                    waveShape, effectHash);
            return sendBufferLocked(singleBuffer, 1);
        }
    }

    /** Sends a single C.2 Ballistic Trajectory (Penetration) packet without disturbing any uncommitted batch. */
    public boolean sendPenetration(
            int busId, int zoneHint, int flags,
            float entryX, float entryY, float entryZ,
            float exitDirX, float exitDirY, float exitDirZ,
            float penetrationDepth, float exitEnergy, float spreadRadius) {
        synchronized (sendLock) {
            writePenetration(singleBuffer, 0, 0L, allocSeqLocked(),
                    busId, zoneHint, flags, entryX, entryY, entryZ,
                    exitDirX, exitDirY, exitDirZ, penetrationDepth, exitEnergy, spreadRadius);
            return sendBufferLocked(singleBuffer, 1);
        }
    }

    /** Sends a Control.SetActiveGame frame without disturbing any uncommitted batch. */
    public boolean sendSetActiveGame(String gameId) {
        synchronized (sendLock) {
            writeSetActiveGame(singleBuffer, 0, gameId);
            return sendBufferLocked(singleBuffer, 1);
        }
    }

    /** Sends a Control.StopByHash frame without disturbing any uncommitted batch (ignores effectHash == 0). */
    public boolean sendStopByHash(int effectHash) {
        if (effectHash == 0) return false;
        synchronized (sendLock) {
            writeStopByHash(singleBuffer, 0, effectHash, true);
            return sendBufferLocked(singleBuffer, 1);
        }
    }

    public long getPacketsSent() {
        synchronized (sendLock) {
            return packetsSent;
        }
    }

    public long getSendErrors() {
        synchronized (sendLock) {
            return sendErrors;
        }
    }

    private int allocSeqLocked() {
        int seq = nextSeq++;
        if (nextSeq == 0) nextSeq = 1;
        return seq;
    }

    private boolean sendBufferLocked(ByteBuffer buf, int count) {
        if (closed || channel == null || count <= 0) return false;
        int totalBytes = count * PACKET_SIZE_BYTES;
        buf.position(0);
        buf.limit(totalBytes);
        try {
            int sent = channel.send(buf, destination);
            if (sent == totalBytes) {
                packetsSent += count;
                return true;
            }
        } catch (Exception ignored) {
            // Silent isolation of network errors (e.g. when Player is closed)
        }
        sendErrors++;
        return false;
    }

    private static void zeroSlice(ByteBuffer buf, int offset, int length) {
        for (int i = 0; i < length; i++) {
            buf.put(offset + i, (byte) 0);
        }
    }

    private static float clampFinite(float v, float lo, float hi, float fallback) {
        if (!Float.isFinite(v)) return fallback;
        return Math.max(lo, Math.min(hi, v));
    }

    @Override
    public void close() {
        synchronized (sendLock) {
            if (closed) return;
            closed = true;
            if (channel != null) {
                try { channel.close(); } catch (Exception ignored) { }
                channel = null;
            }
        }
    }
}
