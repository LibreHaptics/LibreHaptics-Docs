# Example 06: LuaJIT FFI (UEVR / Unreal Engine 4 & 5 VR)

Uses the single-file client [`sdk/lua/lh_client.lua`](../../sdk/lua/lh_client.lua) (zero external libraries: native `ws2_32` on Windows and `libc` on Linux).

Demonstrates:
- exact 32-bit **FNV-1a** hashing using FFI `uint64_t` arithmetic (avoiding Lua 53-bit `double` precision loss),
- **Unreal Engine** coordinate projection (left-handed `Z-up`, `+X` forward, `+Y` right, centimeters) onto the pure TCS torso cylinder,
- sending `Control.SetActiveGame`, single & batched (`send_batch`) impacts, C.2 `Penetration` frames, and `Control.StopByHash`.

## Running (`luajit`)

```bash
luajit examples/06-lua-uevr/uevr_example.lua --self-test
luajit examples/06-lua-uevr/uevr_example.lua --demo
luajit examples/06-lua-uevr/uevr_example.lua --parity-hex
luajit examples/06-lua-uevr/uevr_example.lua --penetration-hex
```
