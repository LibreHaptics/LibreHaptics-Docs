// LibreHaptics single-file Dual-Transport client (Windows & Proton 128 KB SHM + non-blocking UDP, ABI v1.1+)
// Compatible with .NET Framework 4.7.2+, .NET Standard 2.0 (Unity Mono / IL2CPP), and .NET 6/8 (C# 7.3+).
// No unsafe code, no System.IO.MemoryMappedFiles dependency, zero hot-path allocations, zero background threads.
// License: MIT OR Apache-2.0

using System;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

namespace LibreHaptics.Sdk
{
    public enum LhBusId : byte
    {
        CriticalImpact = 0,
        WeaponRecoil   = 1,
        Environment    = 2,
        PlayerVitals   = 3,
        UiFeedback     = 4
    }

    public enum LhPayloadType : byte
    {
        Parametric = 0,
        PcmStream  = 1,
        Legacy     = 2,
        Control    = 3
    }

    public enum LhControlOp : byte
    {
        None          = 0,
        SetActiveGame = 1,
        StopByHash    = 2
    }

    public enum LhZoneHint : byte
    {
        Torso     = 0,
        Head      = 1,
        ArmLeft   = 2,
        ArmRight  = 3,
        HandLeft  = 4,
        HandRight = 5,
        Feet      = 6
    }

    public enum LhWaveShape : byte
    {
        Sine     = 0,
        Triangle = 1,
        Square   = 2,
        Noise    = 3,
        Impulse  = 4
    }

    [Flags]
    public enum LhFlags : ushort
    {
        None          = 0,
        ActiveBraking = 1 << 0, // 0x0001
        BypassLimiter = 1 << 1, // 0x0002
        Penetration   = 1 << 2, // 0x0004
        Headshot      = 1 << 3, // 0x0008
        PreferEms     = 1 << 4, // 0x0010
        SuppressEms   = 1 << 5, // 0x0020
        ReplaceByHash = 1 << 6, // 0x0040
        StopByHash    = 1 << 7, // 0x0080
        Sustained     = 1 << 8, // 0x0100
        SuppressVibro = 1 << 9  // 0x0200
    }

    /// <summary>Optional emergency datagram fallback (e.g. AndroidJavaObject for Unity IL2CPP on Meta Quest).</summary>
    public interface ILhDatagramFallback : IDisposable
    {
        bool TrySend(byte[] buffer, int length);
    }

    /// <summary>Strict 64-byte LibreHaptics ABI v1.1+ packet (Little-Endian).</summary>
    public struct LhEventPacket
    {
        public const int PacketSizeBytes = 64;
        public const int MaxBatchPackets = 8;
        public const int MaxGameIdBytes  = 24;

        public ulong TargetDisplayTimeNs;
        public uint SequenceId;
        public LhBusId BusId;
        public LhPayloadType PayloadType;
        public LhZoneHint ZoneHint;
        public LhFlags Flags;
        public float EntryPosX;
        public float EntryPosY;
        public float EntryPosZ;
        public float SpreadRadius;

        // Variant C.1: Parametric
        public float Energy;
        public float AttackSharpness;
        public float BaseFreqHz;
        public float FreqGlideHz;
        public float DecayMs;
        public LhWaveShape WaveShape;
        public uint EffectHash;

        // Variant C.4: Control
        public LhControlOp ControlOp;
        public string ControlGameId;

        public static LhEventPacket CreateParametric(
            LhBusId bus,
            LhZoneHint zone,
            LhFlags flags,
            float x, float y, float z,
            float spreadRadius,
            float energy,
            float attackSharpness = 0.8f,
            float baseFreqHz = 120f,
            float freqGlideHz = 0f,
            float decayMs = 95f,
            LhWaveShape waveShape = LhWaveShape.Sine,
            uint effectHash = 0u,
            uint sequenceId = 0u)
        {
            return new LhEventPacket
            {
                TargetDisplayTimeNs = 0ul,
                SequenceId = sequenceId,
                BusId = bus,
                PayloadType = LhPayloadType.Parametric,
                ZoneHint = zone,
                Flags = flags,
                EntryPosX = IsFinite(x) ? x : 0f,
                EntryPosY = IsFinite(y) ? y : 0f,
                EntryPosZ = IsFinite(z) ? z : 1f,
                SpreadRadius = ClampFinite(spreadRadius, 0.01f, 2.50f, 0.25f),
                Energy = ClampFinite(energy, 0f, 2.0f, 0f),
                AttackSharpness = ClampFinite(attackSharpness, 0f, 1.0f, 0.5f),
                BaseFreqHz = ClampFinite(baseFreqHz, 5f, 500f, 120f),
                FreqGlideHz = ClampFinite(freqGlideHz, -450f, 450f, 0f),
                DecayMs = ClampFinite(decayMs, 1f, 10000f, 95f),
                WaveShape = waveShape,
                EffectHash = effectHash
            };
        }

        public static LhEventPacket CreateSetActiveGame(string gameId)
        {
            return new LhEventPacket
            {
                PayloadType = LhPayloadType.Control,
                ControlOp = LhControlOp.SetActiveGame,
                ControlGameId = gameId ?? string.Empty
            };
        }

        public static LhEventPacket CreateStopByHash(uint effectHash, bool asControl = true)
        {
            if (asControl)
            {
                return new LhEventPacket
                {
                    PayloadType = LhPayloadType.Control,
                    ControlOp = LhControlOp.StopByHash,
                    EffectHash = effectHash
                };
            }
            return new LhEventPacket
            {
                PayloadType = LhPayloadType.Parametric,
                Flags = LhFlags.StopByHash,
                EffectHash = effectHash
            };
        }

        /// <summary>Serializes the packet to exactly 64 Little-Endian bytes with zero hot-path allocations.</summary>
        public void WriteTo(byte[] dest, int offset)
        {
            if (dest == null || offset < 0 || offset + PacketSizeBytes > dest.Length)
                throw new ArgumentOutOfRangeException(nameof(offset));

            Array.Clear(dest, offset, PacketSizeBytes);

            WriteU64LE(dest, offset + 0x00, TargetDisplayTimeNs);
            WriteU32LE(dest, offset + 0x08, SequenceId);
            dest[offset + 0x0C] = (byte)BusId;
            dest[offset + 0x0D] = (byte)PayloadType;
            dest[offset + 0x0E] = (byte)ZoneHint;
            dest[offset + 0x0F] = 0;
            WriteU16LE(dest, offset + 0x10, (ushort)Flags);
            WriteU16LE(dest, offset + 0x12, 0);
            WriteF32LE(dest, offset + 0x14, EntryPosX);
            WriteF32LE(dest, offset + 0x18, EntryPosY);
            WriteF32LE(dest, offset + 0x1C, EntryPosZ);
            WriteF32LE(dest, offset + 0x20, SpreadRadius);

            if (PayloadType == LhPayloadType.Control)
            {
                dest[offset + 0x24] = (byte)ControlOp;
                if (ControlOp == LhControlOp.SetActiveGame && !string.IsNullOrEmpty(ControlGameId))
                {
                    string trimmed = ControlGameId.Trim();
                    byte[] utf8 = Encoding.UTF8.GetBytes(trimmed);
                    int len = utf8.Length > MaxGameIdBytes ? MaxGameIdBytes : utf8.Length;
                    Buffer.BlockCopy(utf8, 0, dest, offset + 0x28, len);
                }
                else if (ControlOp == LhControlOp.StopByHash)
                {
                    WriteU32LE(dest, offset + 0x3C, EffectHash);
                }
                return;
            }

            WriteF32LE(dest, offset + 0x24, Energy);
            WriteF32LE(dest, offset + 0x28, AttackSharpness);
            WriteF32LE(dest, offset + 0x2C, BaseFreqHz);
            WriteF32LE(dest, offset + 0x30, FreqGlideHz);
            WriteF32LE(dest, offset + 0x34, DecayMs);
            dest[offset + 0x38] = (byte)WaveShape;
            WriteU32LE(dest, offset + 0x3C, EffectHash);
        }

        private static bool IsFinite(float v) => !float.IsNaN(v) && !float.IsInfinity(v);

        private static float ClampFinite(float v, float lo, float hi, float fallback)
        {
            if (!IsFinite(v)) return fallback;
            if (v < lo) return lo;
            if (v > hi) return hi;
            return v;
        }

        private static void WriteU16LE(byte[] b, int o, ushort v)
        {
            b[o] = (byte)(v & 0xFF);
            b[o + 1] = (byte)((v >> 8) & 0xFF);
        }

        private static void WriteU32LE(byte[] b, int o, uint v)
        {
            b[o] = (byte)(v & 0xFF);
            b[o + 1] = (byte)((v >> 8) & 0xFF);
            b[o + 2] = (byte)((v >> 16) & 0xFF);
            b[o + 3] = (byte)((v >> 24) & 0xFF);
        }

        private static void WriteU64LE(byte[] b, int o, ulong v)
        {
            WriteU32LE(b, o, (uint)(v & 0xFFFFFFFFul));
            WriteU32LE(b, o + 4, (uint)(v >> 32));
        }

        [StructLayout(LayoutKind.Explicit)]
        private struct FloatIntUnion
        {
            [FieldOffset(0)] public float F;
            [FieldOffset(0)] public uint U;
        }

        private static void WriteF32LE(byte[] b, int o, float v)
        {
            var u = new FloatIntUnion { F = v };
            WriteU32LE(b, o, u.U);
        }
    }

    /// <summary>Canonical FNV-1a 32-bit hash (UTF-8, ASCII lowercase). "Flashlight" -> 0xE7060113, "Shotgun2x" -> 0x850757E7.</summary>
    public static class LhHash
    {
        public const uint OffsetBasis = 2166136261u;
        public const uint Prime       = 16777619u;

        public static uint ComputeFnv1a32(string effectId)
        {
            if (string.IsNullOrEmpty(effectId)) return 0u;
            byte[] utf8 = Encoding.UTF8.GetBytes(effectId);
            uint hash = OffsetBasis;
            unchecked
            {
                for (int i = 0; i < utf8.Length; i++)
                {
                    byte c = utf8[i];
                    if (c >= (byte)'A' && c <= (byte)'Z') c = (byte)(c + 32);
                    hash ^= c;
                    hash *= Prime;
                }
            }
            return hash;
        }
    }

    /// <summary>
    /// Thread-safe, non-blocking LibreHaptics client (zero background threads, preallocated buffer).
    /// When enableWindowsShm is true on Windows/Proton, probes Local\LH_SharedHapticInterface_v1 first,
    /// then LH_SHM_PATH / Z:\dev\shm\librehaptics_loom_v1 (Proton/Wine), and automatically falls back to UDP.
    /// </summary>
    public sealed class LhClient : IDisposable
    {
        public const string DefaultHost = "127.0.0.1";
        public const int DefaultPort = 19800;
        public const string WindowsShmName = @"Local\LH_SharedHapticInterface_v1";
        public const string ProtonShmPath = @"Z:\dev\shm\librehaptics_loom_v1";
        public const uint ShmMagic = 0x4D4F4F4Cu; // 'LOOM'

        private const int ShmTotalSize = 131072;
        private const int ShmRingOffset = 256;
        private const long ShmRetryIntervalMs = 3000L;

        private const uint FileMapReadWrite = 0x0006u;        // FILE_MAP_READ | FILE_MAP_WRITE
        private const uint GenericReadWrite = 0xC0000000u;    // GENERIC_READ | GENERIC_WRITE
        private const uint FileShareReadWriteDelete = 0x07u;  // READ | WRITE | DELETE
        private const uint OpenExisting = 3u;
        private const uint FileAttributeNormal = 0x80u;
        private const uint PageReadWrite = 0x04u;
        private static readonly IntPtr InvalidHandleValue = new IntPtr(-1);

        [DllImport("kernel32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
        private static extern IntPtr OpenFileMappingA(uint dwDesiredAccess, bool bInheritHandle, string lpName);

        [DllImport("kernel32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
        private static extern IntPtr CreateFileA(
            string lpFileName, uint dwDesiredAccess, uint dwShareMode,
            IntPtr lpSecurityAttributes, uint dwCreationDisposition,
            uint dwFlagsAndAttributes, IntPtr hTemplateFile);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool GetFileSizeEx(IntPtr hFile, out long lpFileSize);

        [DllImport("kernel32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
        private static extern IntPtr CreateFileMappingA(
            IntPtr hFile, IntPtr lpFileMappingAttributes, uint flProtect,
            uint dwMaximumSizeHigh, uint dwMaximumSizeLow, string lpName);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr MapViewOfFile(
            IntPtr hFileMappingObject, uint dwDesiredAccess,
            uint dwFileOffsetHigh, uint dwFileOffsetLow, UIntPtr dwNumberOfBytesToMap);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool UnmapViewOfFile(IntPtr lpBaseAddress);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool CloseHandle(IntPtr hObject);

        private readonly object _syncRoot = new object();
        private readonly byte[] _scratch = new byte[LhEventPacket.PacketSizeBytes * LhEventPacket.MaxBatchPackets];
        private readonly LhEventPacket[] _singleSlot = new LhEventPacket[1];
        private readonly bool _enableWindowsShm;
        private readonly Func<string, int, ILhDatagramFallback> _fallbackFactory;
        private readonly string _host;
        private readonly int _port;

        private Socket _udpSocket;
        private IPEndPoint _udpEndPoint;
        private bool _socketFailed;
        private ILhDatagramFallback _fallback;

        private IntPtr _shmMap = IntPtr.Zero;
        private IntPtr _shmView = IntPtr.Zero;
        private uint _shmCapacity = 1020u;
        private long _lastShmTryMs = -ShmRetryIntervalMs;

        private uint _nextSeq = 1u;
        private bool _disposed;

        public long PacketsSent { get; private set; }
        public long SendErrors { get; private set; }

        public LhClient(
            string host = DefaultHost,
            int port = DefaultPort,
            bool enableWindowsShm = false,
            Func<string, int, ILhDatagramFallback> androidFallbackFactory = null)
        {
            _host = string.IsNullOrWhiteSpace(host) ? DefaultHost : host.Trim();
            _port = (port > 0 && port <= 65535) ? port : DefaultPort;
            _enableWindowsShm = enableWindowsShm && RuntimeInformation.IsOSPlatform(OSPlatform.Windows);
            _fallbackFactory = androidFallbackFactory;
        }

        public bool Send(LhEventPacket packet)
        {
            lock (_syncRoot)
            {
                _singleSlot[0] = packet;
                return SendBatchLocked(_singleSlot, 1);
            }
        }

        public bool SendSetActiveGame(string gameId) => Send(LhEventPacket.CreateSetActiveGame(gameId));

        public bool SendStopByHash(uint effectHash) => Send(LhEventPacket.CreateStopByHash(effectHash, asControl: true));

        public bool SendBatch(LhEventPacket[] packets, int count)
        {
            lock (_syncRoot)
            {
                return SendBatchLocked(packets, count);
            }
        }

        private bool SendBatchLocked(LhEventPacket[] packets, int count)
        {
            if (_disposed || packets == null || count <= 0) return false;
            if (count > packets.Length) count = packets.Length;
            if (count > LhEventPacket.MaxBatchPackets) count = LhEventPacket.MaxBatchPackets;

            for (int i = 0; i < count; i++)
            {
                LhEventPacket pkt = packets[i];
                if (pkt.SequenceId == 0u && pkt.PayloadType != LhPayloadType.Control)
                {
                    pkt.SequenceId = _nextSeq++;
                }
                pkt.WriteTo(_scratch, i * LhEventPacket.PacketSizeBytes);
            }

            if (_enableWindowsShm && TryWriteShmLocked(count))
            {
                PacketsSent += count;
                return true;
            }

            int totalBytes = count * LhEventPacket.PacketSizeBytes;
            if (TrySendUdpLocked(_scratch, totalBytes))
            {
                PacketsSent += count;
                return true;
            }

            SendErrors++;
            return false;
        }

        private bool TryOpenShmLocked()
        {
            IntPtr hMap = OpenFileMappingA(FileMapReadWrite, false, WindowsShmName);
            if (hMap == IntPtr.Zero)
            {
                string shmPath = Environment.GetEnvironmentVariable("LH_SHM_PATH");
                if (string.IsNullOrWhiteSpace(shmPath))
                {
                    shmPath = ProtonShmPath;
                }

                IntPtr hFile = CreateFileA(
                    shmPath, GenericReadWrite, FileShareReadWriteDelete,
                    IntPtr.Zero, OpenExisting, FileAttributeNormal, IntPtr.Zero);

                if (hFile != IntPtr.Zero && hFile != InvalidHandleValue)
                {
                    try
                    {
                        if (GetFileSizeEx(hFile, out long fileSize) && fileSize >= ShmTotalSize)
                        {
                            hMap = CreateFileMappingA(hFile, IntPtr.Zero, PageReadWrite, 0u, (uint)ShmTotalSize, null);
                        }
                    }
                    finally
                    {
                        CloseHandle(hFile);
                    }
                }
            }

            if (hMap == IntPtr.Zero) return false;

            IntPtr view = MapViewOfFile(hMap, FileMapReadWrite, 0u, 0u, new UIntPtr((uint)ShmTotalSize));
            if (view == IntPtr.Zero)
            {
                CloseHandle(hMap);
                return false;
            }

            uint magic = unchecked((uint)Marshal.ReadInt32(view, 4));
            uint cap = unchecked((uint)Marshal.ReadInt32(view, 16));
            if (magic != ShmMagic || cap == 0u || cap > 1020u)
            {
                UnmapViewOfFile(view);
                CloseHandle(hMap);
                return false;
            }

            _shmMap = hMap;
            _shmView = view;
            _shmCapacity = cap;
            return true;
        }

        private bool TryWriteShmLocked(int count)
        {
            try
            {
                if (_shmView == IntPtr.Zero)
                {
                    long nowMs = (Stopwatch.GetTimestamp() * 1000L) / Stopwatch.Frequency;
                    if (nowMs - _lastShmTryMs < ShmRetryIntervalMs) return false;
                    _lastShmTryMs = nowMs;

                    if (!TryOpenShmLocked()) return false;
                }

                // Verify magic on every write so Player restarts (unlink + zero magic) trigger immediate fallback
                uint currentMagic = unchecked((uint)Marshal.ReadInt32(_shmView, 4));
                if (currentMagic != ShmMagic)
                {
                    CloseShmLocked();
                    return false;
                }

                uint head = unchecked((uint)Marshal.ReadInt32(_shmView, 8));
                uint tail = unchecked((uint)Marshal.ReadInt32(_shmView, 12));
                uint used = unchecked(head - tail);
                if (used >= _shmCapacity || (_shmCapacity - used) < (uint)count)
                {
                    return false; // Ring full: fall back to UDP instead of silently dropping
                }

                for (int i = 0; i < count; i++)
                {
                    int slotOffset = ShmRingOffset + (int)(head % _shmCapacity) * LhEventPacket.PacketSizeBytes;
                    Marshal.Copy(_scratch, i * LhEventPacket.PacketSizeBytes, IntPtr.Add(_shmView, slotOffset), LhEventPacket.PacketSizeBytes);
                    unchecked { head++; }
                }
                Thread.MemoryBarrier();
                Marshal.WriteInt32(_shmView, 8, unchecked((int)head));
                return true;
            }
            catch
            {
                CloseShmLocked();
                return false;
            }
        }

        private bool TrySendUdpLocked(byte[] buffer, int length)
        {
            if (!_socketFailed)
            {
                try
                {
                    if (_udpSocket == null)
                    {
                        IPAddress ip;
                        if (_host.Equals("localhost", StringComparison.OrdinalIgnoreCase))
                        {
                            ip = IPAddress.Loopback;
                        }
                        else if (!IPAddress.TryParse(_host, out ip))
                        {
                            _socketFailed = true;
                            return false;
                        }

                        _udpEndPoint = new IPEndPoint(ip, _port);
                        _udpSocket = new Socket(ip.AddressFamily, SocketType.Dgram, ProtocolType.Udp)
                        {
                            Blocking = false
                        };
                    }
                    return _udpSocket.SendTo(buffer, 0, length, SocketFlags.None, _udpEndPoint) == length;
                }
                catch (SocketException ex) when (ex.SocketErrorCode == SocketError.WouldBlock ||
                ex.SocketErrorCode == SocketError.ConnectionReset ||
                ex.SocketErrorCode == SocketError.ConnectionRefused)
                {
                    return false;
                }
                catch
                {
                    _socketFailed = true;
                    try { _udpSocket?.Dispose(); } catch { }
                    _udpSocket = null;
                }
            }

            if (_fallbackFactory != null)
            {
                try
                {
                    if (_fallback == null)
                    {
                        _fallback = _fallbackFactory(_host, _port);
                    }
                    return _fallback != null && _fallback.TrySend(buffer, length);
                }
                catch
                {
                    return false;
                }
            }
            return false;
        }

        private void CloseShmLocked()
        {
            if (_shmView != IntPtr.Zero)
            {
                try { UnmapViewOfFile(_shmView); } catch { }
                _shmView = IntPtr.Zero;
            }
            if (_shmMap != IntPtr.Zero)
            {
                try { CloseHandle(_shmMap); } catch { }
                _shmMap = IntPtr.Zero;
            }
        }

        public void Dispose()
        {
            lock (_syncRoot)
            {
                if (_disposed) return;
                _disposed = true;
                CloseShmLocked();
                try { _udpSocket?.Dispose(); } catch { }
                try { _fallback?.Dispose(); } catch { }
                _udpSocket = null;
                _fallback = null;
            }
        }
    }
}
