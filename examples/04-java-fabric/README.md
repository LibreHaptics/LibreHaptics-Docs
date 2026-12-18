# Przykład 04 — Java 17 (Minecraft / QuestCraft / Vivecraft — Fabric)

Zawiera:
1. **`Main.java`** — uruchamialny przykład Java 17 korzystający z [`sdk/java/LhClient.java`](../../sdk/java/LhClient.java), z projekcją współrzędnych **Minecraft (prawoskrętny `Y-up`, `yaw=0° → +Z` Południe)** na czysty cylinder TCS, obsługą obrażeń, bloku tarczą, naciągu łuku (`ReplaceByHash | Sustained` + `StopByHash`) i testem loopback UDP.
2. **`FabricModTemplate.java.example`** — gotowy szablon `ClientModInitializer` dla moda Fabric (`"environment": "client"`).

## Kompilacja i uruchomienie

```bash
mkdir -p /tmp/lh_java
javac -d /tmp/lh_java sdk/java/LhClient.java examples/04-java-fabric/Main.java
java -cp /tmp/lh_java Main --self-test
java -cp /tmp/lh_java Main --demo
java -cp /tmp/lh_java Main --parity-hex
```
