# Example 04: Java 17 (Minecraft / QuestCraft / Vivecraft - Fabric)

Contains:
1. **`Main.java`**: runnable Java 17 example using [`sdk/java/LhClient.java`](../../sdk/java/LhClient.java), demonstrating **Minecraft (right-handed `Y-up`, `yaw=0° -> +Z` South)** coordinate projection onto the pure TCS torso cylinder, damage handling, shield blocks, bow draw (`ReplaceByHash | Sustained` + `StopByHash`), and loopback UDP tests.
2. **`FabricModTemplate.java.example`**: ready-to-adapt `ClientModInitializer` template for a Fabric client mod (`"environment": "client"`).

## Building and Running

```bash
mkdir -p /tmp/lh_java
javac -d /tmp/lh_java sdk/java/LhClient.java examples/04-java-fabric/Main.java
java -cp /tmp/lh_java Main --self-test
java -cp /tmp/lh_java Main --demo
java -cp /tmp/lh_java Main --parity-hex
java -cp /tmp/lh_java Main --penetration-hex
```
