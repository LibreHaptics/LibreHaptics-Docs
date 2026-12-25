# Example 03: C# (.NET 8 + Unity Harmony / MelonLoader / BepInEx Template)

This directory contains:
1. **`LhUnityExample.csproj` + `Program.cs`**: runnable .NET 8 project linking [`sdk/csharp/LhClient.cs`](../../sdk/csharp/LhClient.cs) directly, demonstrating **Unity LH `Y-up` -> TCS** projection, batch sending, and loopback UDP tests.
2. **`UnityHarmonyTemplate.cs.example`**: ready-to-paste Unity mod template (MelonLoader / BepInEx / LemonLoader + Harmony) with defensive patterns (`Camera.main`, `Nullable<Vector3>`, `IsLocalPlayer` filter, rate-limited `try/catch` logging, and `AndroidJavaUdpFallback` for Quest IL2CPP).

## Running on PC (.NET 8)

```bash
dotnet run --project examples/03-unity-csharp/LhUnityExample.csproj -- --self-test
dotnet run --project examples/03-unity-csharp/LhUnityExample.csproj -- --demo
dotnet run --project examples/03-unity-csharp/LhUnityExample.csproj -- --parity-hex
dotnet run --project examples/03-unity-csharp/LhUnityExample.csproj -- --penetration-hex
```
