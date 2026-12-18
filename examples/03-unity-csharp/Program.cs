// Przykład 03 — Uruchamialny self-test i demo C# (projekcja Unity LH Y-up -> TCS)
// Licencja: MIT OR Apache-2.0

using System;
using System.Net;
using System.Net.Sockets;
using System.Numerics;
using System.Text;
using LibreHaptics.Sdk;

internal static class Program
{
    /// <summary>Projekcja Unity (lewoskrętny Y-up, +Z przód, +X prawo) na czysty cylinder TCS.</summary>
    private static (float x, float y, float z) ProjectUnityToTcs(
        Vector3 hitWorld, Vector3 chestWorld, Vector3 hmdForwardWorld, float halfTorsoH = 0.30f)
    {
        var fwd = new Vector3(hmdForwardWorld.X, 0f, hmdForwardWorld.Z);
        if (fwd.LengthSquared() < 1e-6f) fwd = Vector3.UnitZ;
        fwd = Vector3.Normalize(fwd);
        // W Unity (układ lewoskrętny Y-up): Cross(up, fwd) = (fwd.z, 0, -fwd.x)
        var right = new Vector3(fwd.Z, 0f, -fwd.X);

        Vector3 d = hitWorld - chestWorld;
        float localRight = Vector3.Dot(d, right);
        float localFwd = Vector3.Dot(d, fwd);
        float len = MathF.Sqrt(localRight * localRight + localFwd * localFwd);

        float ux = len > 1e-4f ? localRight / len : 0f;
        float uz = len > 1e-4f ? localFwd / len : 1f;
        float ty = Math.Clamp(d.Y / halfTorsoH, -0.85f, 0.85f);
        return (ux, ty, uz);
    }

    private static LhEventPacket BuildParityPacket() =>
        LhEventPacket.CreateParametric(
            bus: LhBusId.CriticalImpact,
            zone: LhZoneHint.Torso,
            flags: LhFlags.ActiveBraking | LhFlags.PreferEms,
            x: 0.0f, y: 0.5f, z: 1.0f, spreadRadius: 0.25f,
            energy: 1.0f, attackSharpness: 0.75f,
            baseFreqHz: 128.0f, freqGlideHz: -64.0f, decayMs: 120.0f,
            waveShape: LhWaveShape.Sine,
            effectHash: LhHash.ComputeFnv1a32("Flashlight"),
            sequenceId: 42u);

    private static int RunSelfTest()
    {
        // 1. Wektory kontrolne FNV-1a
        if (LhHash.ComputeFnv1a32(null) != 0u || LhHash.ComputeFnv1a32("") != 0u) return 10;
        if (LhHash.ComputeFnv1a32("Flashlight") != 0xE7060113u) return 11;
        if (LhHash.ComputeFnv1a32("Shotgun2x") != 0x850757E7u) return 12;

        // 2. Projekcja Unity LH Y-up (gracz patrzy w +Z -> prawo to +X)
        var chest = new Vector3(0f, 1.3f, 0f);
        var f = ProjectUnityToTcs(new Vector3(0f, 1.3f, 5f), chest, Vector3.UnitZ);
        var b = ProjectUnityToTcs(new Vector3(0f, 1.3f, -5f), chest, Vector3.UnitZ);
        var r = ProjectUnityToTcs(new Vector3(5f, 1.3f, 0f), chest, Vector3.UnitZ);
        var l = ProjectUnityToTcs(new Vector3(-5f, 1.3f, 0f), chest, Vector3.UnitZ);
        if (MathF.Abs(f.z - 1f) > 0.01f || MathF.Abs(b.z + 1f) > 0.01f) return 20;
        if (MathF.Abs(r.x - 1f) > 0.01f || MathF.Abs(l.x + 1f) > 0.01f) return 21;

        // Gracz obrócony w prawo (+X) -> przód to +X, prawo to -Z
        var rTurn = ProjectUnityToTcs(new Vector3(0f, 1.3f, -5f), chest, Vector3.UnitX);
        if (MathF.Abs(rTurn.x - 1f) > 0.01f || MathF.Abs(rTurn.z) > 0.01f) return 22;

        // 3. Loopback UDP
        using var rx = new UdpClient(new IPEndPoint(IPAddress.Loopback, 0));
        rx.Client.ReceiveTimeout = 1000;
        int port = ((IPEndPoint)rx.Client.LocalEndPoint).Port;

        using var client = new LhClient("127.0.0.1", port, enableWindowsShm: false);
        if (!client.SendSetActiveGame("mod-UnitySample")) return 30;
        IPEndPoint remote = null;
        byte[] g = rx.Receive(ref remote);
        if (g.Length != 64 || g[0x0D] != (byte)LhPayloadType.Control || g[0x24] != (byte)LhControlOp.SetActiveGame) return 31;
        string gameId = Encoding.UTF8.GetString(g, 0x28, 15);
        if (gameId != "mod-UnitySample") return 32;

        // Batch 2-pakietowy (cięcie mieczem: ramię EMS + lekki rezonans barku wibro)
        uint swordHash = LhHash.ComputeFnv1a32("SwordSlash");
        var batch = new[]
        {
            LhEventPacket.CreateParametric(LhBusId.WeaponRecoil, LhZoneHint.ArmRight,
                LhFlags.ActiveBraking | LhFlags.PreferEms, 1.40f, 0.35f, 0.25f, 0.30f,
                0.78f, 0.94f, 180f, -70f, 65f, LhWaveShape.Triangle, swordHash),
            LhEventPacket.CreateParametric(LhBusId.WeaponRecoil, LhZoneHint.Torso,
                LhFlags.SuppressEms, 0.48f, 0.58f, 0.92f, 0.45f,
                0.50f, 0.75f, 110f, -30f, 95f, LhWaveShape.Sine, swordHash)
        };
        if (!client.SendBatch(batch, batch.Length)) return 33;
        byte[] rxBatch = rx.Receive(ref remote);
        if (rxBatch.Length != 128) return 34;

        if (!client.SendStopByHash(swordHash)) return 35;
        byte[] stop = rx.Receive(ref remote);
        if (stop.Length != 64 || stop[0x0D] != (byte)LhPayloadType.Control || stop[0x24] != (byte)LhControlOp.StopByHash) return 36;

        Console.WriteLine($"[OK] C# self-test PASSED (ABI=64B, Unity LH projection, batch=128B, port={port})");
        return 0;
    }

    private static int Main(string[] args)
    {
        if (args.Length > 0 && args[0] == "--parity-hex")
        {
            var buf = new byte[64];
            BuildParityPacket().WriteTo(buf, 0);
            Console.WriteLine(Convert.ToHexString(buf).ToLowerInvariant());
            return 0;
        }
        if (args.Length > 0 && args[0] == "--self-test")
        {
            return RunSelfTest();
        }

        string host = args.Length > 1 ? args[1] : LhClient.DefaultHost;
        int port = args.Length > 2 && int.TryParse(args[2], out int p) ? p : LhClient.DefaultPort;
        using var client = new LhClient(host, port);
        client.SendSetActiveGame("mod-UnitySample");
        var (x, y, z) = ProjectUnityToTcs(new Vector3(1.5f, 1.45f, 2.0f), new Vector3(0f, 1.3f, 0f), Vector3.UnitZ);
        client.Send(LhEventPacket.CreateParametric(
            LhBusId.CriticalImpact, LhZoneHint.Torso, LhFlags.ActiveBraking | LhFlags.PreferEms,
            x, y, z, 0.40f, 0.85f, 0.90f, 140f, -50f, 115f, LhWaveShape.Sine,
            LhHash.ComputeFnv1a32("DamageBullet")));
        Console.WriteLine($"[C# demo] Wyslano {client.PacketsSent} pakietow na {host}:{port}");
        return 0;
    }
}
