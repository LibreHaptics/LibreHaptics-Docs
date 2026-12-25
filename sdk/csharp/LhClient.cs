// LibreHaptics single-file Dual-Transport client (Windows, Proton & Linux 128 KB SHM + non-blocking UDP, ABI v1.1+)
// Compatible with .NET Framework 4.7.2+, .NET Standard 2.0 (Unity Mono / IL2CPP), and .NET 6/8 (C# 7.3+).
// No unsafe code, no System.IO.MemoryMappedFiles dependency, zero hot-path allocations, zero background threads.
// License: MIT OR Apache-2.0

using System;
using System.Diagnostics;
using System.IO;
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

        // Variant C.2: Ballistic Trajectory (Flags has LhFlags.Penetration; bytes 0x38..0x3F remain 0)
        public float ExitDirX;
        public float ExitDirY;
        public float ExitDirZ;
        public float PenetrationDepth;
        public float ExitEnergy;

        // Variant C.4: Control
        public LhControlOp ControlOp;
        public string ControlGameId;

        /// <summary>Builds a sanitized C.1 Parametric packet (strips LhFlags.Penetration).</summary>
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
                Flags = flags & ~LhFlags.Penetration,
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

        /// <summary>
        /// Builds a sanitized C.2 Ballistic Trajectory (Penetration) packet matching LH_EventPacket.CreatePenetration.
        /// Always sets LhFlags.Penetration, normalizes exit direction, and leaves bytes 0x38..0x3F strictly 0.
        /// </summary>
        public static LhEventPacket CreatePenetration(
            LhBusId bus,
            LhZoneHint zone,
            LhFlags flags,
            float entryX, float entryY, float entryZ,
            float exitDirX, float exitDirY, float exitDirZ,
            float penetrationDepth,
            float exitEnergy,
            float spreadRadius = 0.16f,
            uint sequenceId = 0u)
        {
            float safeX = IsFinite(entryX) ? entryX : 0f;
            float safeY = IsFinite(entryY) ? entryY : 0f;
            float safeZ = IsFinite(entryZ) ? entryZ : 1.0f;

            float nx = 0f;
            float ny = 0f;
            float nz = safeZ < 0f ? 1.0f : -1.0f;
            if (IsFinite(exitDirX) && IsFinite(exitDirY) && IsFinite(exitDirZ))
            {
                float lenSq = exitDirX * exitDirX + exitDirY * exitDirY + exitDirZ * exitDirZ;
                if (IsFinite(lenSq) && lenSq > 1e-6f)
                {
                    float len = (float)Math.Sqrt(lenSq);
                    nx = exitDirX / len;
                    ny = exitDirY / len;
                    nz = exitDirZ / len;
                }
            }

            return new LhEventPacket
            {
                TargetDisplayTimeNs = 0ul,
                SequenceId = sequenceId,
                BusId = bus,
                PayloadType = LhPayloadType.Parametric,
                ZoneHint = zone,
                Flags = flags | LhFlags.Penetration,
                EntryPosX = safeX,
                EntryPosY = safeY,
                EntryPosZ = safeZ,
                SpreadRadius = ClampFinite(spreadRadius, 0.01f, 2.50f, 0.16f),
                ExitDirX = nx,
                ExitDirY = ny,
                ExitDirZ = nz,
                PenetrationDepth = ClampFinite(penetrationDepth, 0f, 1.0f, 0f),
                ExitEnergy = ClampFinite(exitEnergy, 0f, 2.0f, 0f)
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

            if ((Flags & LhFlags.Penetration) != 0)
            {
                WriteF32LE(dest, offset + 0x24, ExitDirX);
                WriteF32LE(dest, offset + 0x28, ExitDirY);
                WriteF32LE(dest, offset + 0x2C, ExitDirZ);
                WriteF32LE(dest, offset + 0x30, PenetrationDepth);
                WriteF32LE(dest, offset + 0x34, ExitEnergy);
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
    /// When enableWindowsShm is true on loopback (port 19800 or LH_SHM_PATH set):
    /// - Windows/Proton: probes Local\LH_SharedHapticInterface_v1, then LH_SHM_PATH / Z:\dev\shm\librehaptics_loom_v1.
    /// - Native Linux: probes LH_SHM_PATH / /dev/shm/librehaptics_loom_v1 via POSIX mmap (zero unsafe code).
    /// Always falls back automatically to non-blocking UDP (and optional ILhDatagramFallback).
    /// </summary>
    public sealed class LhClient : IDisposable
    {
        public const string DefaultHost = "127.0.0.1";
        public const int DefaultPort = 19800;
        public const string WindowsShmName = @"Local\LH_SharedHapticInterface_v1";
        public const string ProtonShmPath = @"Z:\dev\shm\librehaptics_loom_v1";
        public const string PosixShmPath = "/dev/shm/librehaptics_loom_v1";
        public const uint ShmMagic = 0x4D4F4F4Cu; // 'LOOM'
        public const uint ShmProtocolVersion = 0x00010000u;

        private const uint ShmProtocolMajorMask = 0xFFFF0000u;
        private const int ShmTotalSize = 131072;
        private const int ShmRingOffset = 256;
        private const long ShmRetryIntervalMs = 3000L;

        // Win32 constants
        private const uint FileMapReadWrite = 0x0006u;        // FILE_MAP_READ | FILE_MAP_WRITE
        private const uint GenericReadWrite = 0xC0000000u;    // GENERIC_READ | GENERIC_WRITE
        private const uint FileShareReadWriteDelete = 0x07u;  // READ | WRITE | DELETE
        private const uint OpenExisting = 3u;
        private const uint FileAttributeNormal = 0x80u;
        private const uint PageReadWrite = 0x04u;
        private static readonly IntPtr InvalidHandleValue = new IntPtr(-1);

        // Linux POSIX constants
        private const int PosixORdwr = 2;
        private const int PosixProtReadWrite = 3;             // PROT_READ | PROT_WRITE
        private const int PosixMapShared = 1;                 // MAP_SHARED
        private static readonly IntPtr PosixMapFailed = new IntPtr(-1);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr OpenFileMappingW(uint dwDesiredAccess, bool bInheritHandle, string lpName);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr CreateFileW(
            string lpFileName, uint dwDesiredAccess, uint dwShareMode,
            IntPtr lpSecurityAttributes, uint dwCreationDisposition,
            uint dwFlagsAndAttributes, IntPtr hTemplateFile);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool GetFileSizeEx(IntPtr hFile, out long lpFileSize);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr CreateFileMappingW(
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

        [DllImport("libc", EntryPoint = "open", CharSet = CharSet.Ansi, SetLastError = true)]
        private static extern int PosixOpen(string pathname, int flags);

        [DllImport("libc", EntryPoint = "close", SetLastError = true)]
        private static extern int PosixClose(int fd);

        [DllImport("libc", EntryPoint = "mmap", SetLastError = true)]
        private static extern IntPtr PosixMmap(IntPtr addr, UIntPtr length, int prot, int flags, int fd, IntPtr offset);

        [DllImport("libc", EntryPoint = "munmap", SetLastError = true)]
        private static extern int PosixMunmap(IntPtr addr, UIntPtr length);

        private readonly object _syncRoot = new object();
        private readonly byte[] _scratch = new byte[LhEventPacket.PacketSizeBytes * LhEventPacket.MaxBatchPackets];
        private readonly byte[] _announceScratch = new byte[LhEventPacket.PacketSizeBytes];
        private readonly LhEventPacket[] _singleSlot = new LhEventPacket[1];
        private readonly bool _isWindows;
        private readonly bool _isLinux;
        private readonly bool _enableShm;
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
        private string _lastGameId;

        private uint _nextSeq = 1u;
        private bool _disposed;

        public long PacketsSent { get; private set; }
        public long ShmPacketsSent { get; private set; }
        public long SendErrors { get; private set; }
        public bool IsShmAttached
        {
            get { lock (_syncRoot) { return _shmView != IntPtr.Zero; } }
        }

        /// <param name="enableWindowsShm">
        /// Enables native 128 KB Shared Memory transport (Windows, Proton/Wine, and Linux POSIX)
        /// when targeting loopback on DefaultPort (19800) or when LH_SHM_PATH is set.
        /// Parameter name kept as enableWindowsShm for source backward compatibility.
        /// </param>
        public LhClient(
            string host = DefaultHost,
            int port = DefaultPort,
            bool enableWindowsShm = false,
            Func<string, int, ILhDatagramFallback> androidFallbackFactory = null)
        {
            _host = string.IsNullOrWhiteSpace(host) ? DefaultHost : host.Trim();
            _port = (port > 0 && port <= 65535) ? port : DefaultPort;
            _isWindows = RuntimeInformation.IsOSPlatform(OSPlatform.Windows);
            _isLinux = RuntimeInformation.IsOSPlatform(OSPlatform.Linux);

            bool isLoopback = _host.Equals(DefaultHost, StringComparison.Ordinal) ||
                              _host.Equals("localhost", StringComparison.OrdinalIgnoreCase);
            bool hasEnvShm = !string.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable("LH_SHM_PATH"));
            _enableShm = enableWindowsShm && (_isWindows || _isLinux) && isLoopback && (_port == DefaultPort || hasEnvShm);
            _fallbackFactory = androidFallbackFactory;
        }

        public bool Send(LhEventPacket packet)
        {
            lock (_syncRoot)
            {
                _singleSlot[0] = packet;
                return SendBatchChunkLocked(_singleSlot, 0, 1);
            }
        }

        public bool SendSetActiveGame(string gameId)
        {
            string trimmed = string.IsNullOrWhiteSpace(gameId) ? null : gameId.Trim();
            lock (_syncRoot)
            {
                _lastGameId = trimmed;
                _singleSlot[0] = LhEventPacket.CreateSetActiveGame(trimmed ?? string.Empty);
                return SendBatchChunkLocked(_singleSlot, 0, 1);
            }
        }

        public bool SendStopByHash(uint effectHash)
        {
            if (effectHash == 0u) return false;
            return Send(LhEventPacket.CreateStopByHash(effectHash, asControl: true));
        }

        public bool SendBatch(LhEventPacket[] packets, int count)
        {
            lock (_syncRoot)
            {
                if (_disposed || packets == null || count <= 0) return false;
                if (count > packets.Length) count = packets.Length;

                bool allOk = true;
                int offset = 0;
                while (offset < count)
                {
                    int chunk = count - offset;
                    if (chunk > LhEventPacket.MaxBatchPackets) chunk = LhEventPacket.MaxBatchPackets;
                    if (!SendBatchChunkLocked(packets, offset, chunk))
                    {
                        allOk = false;
                    }
                    offset += chunk;
                }
                return allOk;
            }
        }

        private bool SendBatchChunkLocked(LhEventPacket[] packets, int startIndex, int count)
        {
            if (_disposed || packets == null || count <= 0) return false;

            bool firstIsSetActiveGame = false;
            for (int i = 0; i < count; i++)
            {
                LhEventPacket pkt = packets[startIndex + i];
                if (i == 0 && pkt.PayloadType == LhPayloadType.Control && pkt.ControlOp == LhControlOp.SetActiveGame)
                {
                    firstIsSetActiveGame = true;
                }
                if (pkt.SequenceId == 0u && pkt.PayloadType != LhPayloadType.Control)
                {
                    uint seq = _nextSeq++;
                    if (_nextSeq == 0u) _nextSeq = 1u;
                    pkt.SequenceId = seq;
                }
                pkt.WriteTo(_scratch, i * LhEventPacket.PacketSizeBytes);
            }

            if (_enableShm && TryWriteShmLocked(count, firstIsSetActiveGame))
            {
                PacketsSent += count;
                ShmPacketsSent += count;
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

        private static long NowMs() => (long)((double)Stopwatch.GetTimestamp() * 1000.0 / Stopwatch.Frequency);

        private static int GetLinuxOpenFlags()
        {
            int flags = PosixORdwr;
            Architecture arch = RuntimeInformation.ProcessArchitecture;
            if (arch == Architecture.X64 || arch == Architecture.X86)
            {
                flags |= 0x20000; // O_NOFOLLOW on Linux x86/x86_64
            }
            else if (arch == Architecture.Arm64 || arch == Architecture.Arm)
            {
                flags |= 0x10000; // O_NOFOLLOW on Linux arm/arm64
            }
            return flags;
        }

        private bool TryOpenWindowsShmLocked()
        {
            IntPtr hMap = OpenFileMappingW(FileMapReadWrite, false, WindowsShmName);
            if (hMap == IntPtr.Zero)
            {
                string shmPath = Environment.GetEnvironmentVariable("LH_SHM_PATH");
                shmPath = string.IsNullOrWhiteSpace(shmPath) ? ProtonShmPath : shmPath.Trim();

                IntPtr hFile = CreateFileW(
                    shmPath, GenericReadWrite, FileShareReadWriteDelete,
                    IntPtr.Zero, OpenExisting, FileAttributeNormal, IntPtr.Zero);

                if (hFile != IntPtr.Zero && hFile != InvalidHandleValue)
                {
                    try
                    {
                        if (GetFileSizeEx(hFile, out long fileSize) && fileSize >= ShmTotalSize)
                        {
                            hMap = CreateFileMappingW(hFile, IntPtr.Zero, PageReadWrite, 0u, (uint)ShmTotalSize, null);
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

            Thread.MemoryBarrier();
            uint proto = unchecked((uint)Marshal.ReadInt32(view, 0));
            uint magic = unchecked((uint)Marshal.ReadInt32(view, 4));
            uint cap = unchecked((uint)Marshal.ReadInt32(view, 16));
            if (magic != ShmMagic ||
                (proto & ShmProtocolMajorMask) != (ShmProtocolVersion & ShmProtocolMajorMask) ||
                cap == 0u || cap > 1020u)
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

        private bool TryOpenLinuxShmLocked()
        {
            string shmPath = Environment.GetEnvironmentVariable("LH_SHM_PATH");
            shmPath = string.IsNullOrWhiteSpace(shmPath) ? PosixShmPath : shmPath.Trim();

            try
            {
                var info = new FileInfo(shmPath);
                if (!info.Exists || (info.Attributes & FileAttributes.ReparsePoint) != 0 || info.Length < ShmTotalSize)
                {
                    return false;
                }
            }
            catch
            {
                return false;
            }

            int fd = PosixOpen(shmPath, GetLinuxOpenFlags());
            if (fd < 0) return false;

            IntPtr view;
            try
            {
                view = PosixMmap(IntPtr.Zero, new UIntPtr((uint)ShmTotalSize), PosixProtReadWrite, PosixMapShared, fd, IntPtr.Zero);
            }
            finally
            {
                PosixClose(fd);
            }

            if (view == IntPtr.Zero || view == PosixMapFailed) return false;

            Thread.MemoryBarrier();
            uint proto = unchecked((uint)Marshal.ReadInt32(view, 0));
            uint magic = unchecked((uint)Marshal.ReadInt32(view, 4));
            uint cap = unchecked((uint)Marshal.ReadInt32(view, 16));
            if (magic != ShmMagic ||
                (proto & ShmProtocolMajorMask) != (ShmProtocolVersion & ShmProtocolMajorMask) ||
                cap == 0u || cap > 1020u)
            {
                PosixMunmap(view, new UIntPtr((uint)ShmTotalSize));
                return false;
            }

            _shmView = view;
            _shmCapacity = cap;
            return true;
        }

        private bool TryPushShmBufferLocked(byte[] src, int count)
        {
            Thread.MemoryBarrier();
            uint head = unchecked((uint)Marshal.ReadInt32(_shmView, 8));
            uint tail = unchecked((uint)Marshal.ReadInt32(_shmView, 12));
            uint used = unchecked(head - tail);
            if (used >= _shmCapacity || (_shmCapacity - used) < (uint)count)
            {
                return false; // Ring full: fall back to UDP without overwriting unread slots
            }

            for (int i = 0; i < count; i++)
            {
                int slotOffset = ShmRingOffset + (int)(head % _shmCapacity) * LhEventPacket.PacketSizeBytes;
                Marshal.Copy(src, i * LhEventPacket.PacketSizeBytes, IntPtr.Add(_shmView, slotOffset), LhEventPacket.PacketSizeBytes);
                unchecked { head++; }
            }
            Thread.MemoryBarrier();
            Marshal.WriteInt32(_shmView, 8, unchecked((int)head));
            return true;
        }

        private bool TryWriteShmLocked(int count, bool firstIsSetActiveGame)
        {
            try
            {
                bool justOpened = false;
                if (_shmView == IntPtr.Zero)
                {
                    long nowMs = NowMs();
                    if (nowMs - _lastShmTryMs < ShmRetryIntervalMs) return false;
                    _lastShmTryMs = nowMs;

                    bool opened = _isWindows ? TryOpenWindowsShmLocked() : (_isLinux && TryOpenLinuxShmLocked());
                    if (!opened) return false;
                    justOpened = true;
                }

                // Verify magic on every write so Player restarts (unlink + zero magic) trigger immediate fallback
                Thread.MemoryBarrier();
                uint currentMagic = unchecked((uint)Marshal.ReadInt32(_shmView, 4));
                if (currentMagic != ShmMagic)
                {
                    CloseShmLocked();
                    _lastShmTryMs = NowMs();
                    return false;
                }

                // Re-announce active game if SHM attached late or after Player restart
                if (justOpened && !firstIsSetActiveGame && !string.IsNullOrEmpty(_lastGameId))
                {
                    LhEventPacket announce = LhEventPacket.CreateSetActiveGame(_lastGameId);
                    announce.WriteTo(_announceScratch, 0);
                    TryPushShmBufferLocked(_announceScratch, 1);
                }

                return TryPushShmBufferLocked(_scratch, count);
            }
            catch
            {
                CloseShmLocked();
                _lastShmTryMs = NowMs();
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
                        if (_isWindows)
                        {
                            try
                            {
                                const int SioUdpConnReset = unchecked((int)0x9800000C);
                                _udpSocket.IOControl(SioUdpConnReset, new byte[] { 0 }, null);
                            }
                            catch { }
                        }
                    }
                    return _udpSocket.SendTo(buffer, 0, length, SocketFlags.None, _udpEndPoint) == length;
                }
                catch (SocketException ex) when (
                    ex.SocketErrorCode == SocketError.WouldBlock ||
                    ex.SocketErrorCode == SocketError.ConnectionReset ||
                    ex.SocketErrorCode == SocketError.ConnectionRefused ||
                    ex.SocketErrorCode == SocketError.NoBufferSpaceAvailable ||
                    ex.SocketErrorCode == SocketError.NetworkUnreachable ||
                    ex.SocketErrorCode == SocketError.HostUnreachable ||
                    ex.SocketErrorCode == SocketError.Interrupted ||
                    ex.SocketErrorCode == SocketError.TimedOut ||
                    ex.SocketErrorCode == SocketError.TryAgain)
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
                if (_isWindows)
                {
                    try { UnmapViewOfFile(_shmView); } catch { }
                }
                else if (_isLinux)
                {
                    try { PosixMunmap(_shmView, new UIntPtr((uint)ShmTotalSize)); } catch { }
                }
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
