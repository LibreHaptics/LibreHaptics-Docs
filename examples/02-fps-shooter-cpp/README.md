# Example 02: Realistic FPS Core in C++17

Modeled after the production `standalone-CSVR` (Counter-Strike 1.6 VR) mod. Demonstrates:
- separating a pure haptic core (zero game engine headers!) from thin game hooks,
- projecting from a **right-handed `Z-up`** engine (GoldSrc / Quake / Source / idTech 4) onto the **pure TCS torso cylinder** (no `Z` flattening and no side-hit duplication),
- weapon-class `spread_radius` progression tuned for ERM vests (`Glock < MP5 < AK47 < AWP`) and `torso_decay >= 92 ms`,
- multi-packet batches sharing one `effect_hash`: 2H weapon recoil (3 packets), `DamageHeadshot` (2 packets: head + upper chest), `Flashbang` (3 packets: temples + chest shockwave),
- **independent debouncers** (buy / armor / weapon / ammo pickups never suppress each other),
- proper lethal hit ordering (`DamageBullet` -> `PlayerDeath`) and post-mortem suppression until `RoundStart`.

## Building and Running

```bash
g++ -std=c++17 -Wall -Wextra -Werror -Isdk/c examples/02-fps-shooter-cpp/fps_haptics_example.cpp -lm -o /tmp/lh_fps_cpp
/tmp/lh_fps_cpp --self-test
/tmp/lh_fps_cpp --demo
/tmp/lh_fps_cpp --parity-hex
/tmp/lh_fps_cpp --penetration-hex
```
