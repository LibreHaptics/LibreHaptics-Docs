# Przykład 03 — C# (.NET 8 + szablon Unity Harmony / MelonLoader / BepInEx)

Ten katalog zawiera:
1. **`LhUnityExample.csproj` + `Program.cs`** — uruchamialny projekt .NET 8 linkujący bezpośrednio [`sdk/csharp/LhClient.cs`](../../sdk/csharp/LhClient.cs), który demonstruje projekcję **Unity LH `Y-up` → TCS**, wysyłkę batchy i testy loopback UDP.
2. **`UnityHarmonyTemplate.cs.example`** — kompletny, gotowy do wklejenia szablon moda Unity (MelonLoader / BepInEx / LemonLoader + Harmony) ze wszystkimi wzorcami defensywnymi (`Camera.main`, `Nullable<Vector3>`, filtr `IsLocalPlayer`, `try/catch` z rate-limitingiem logów oraz `AndroidJavaUdpFallback` dla Quest IL2CPP!).

## Uruchomienie na PC (.NET 8)

```bash
dotnet run --project examples/03-unity-csharp/LhUnityExample.csproj -- --self-test
dotnet run --project examples/03-unity-csharp/LhUnityExample.csproj -- --demo
dotnet run --project examples/03-unity-csharp/LhUnityExample.csproj -- --parity-hex
```
