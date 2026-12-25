# Example 01: Minimal Client in C11 (`lh_client.h`)

Minimal runnable program in pure **C11** using the single-file header [`sdk/c/lh_client.h`](../../sdk/c/lh_client.h).

## Building (Linux / macOS)

```bash
gcc -std=c11 -Wall -Wextra -Werror -Isdk/c examples/01-minimal-c/main.c -lm -o /tmp/lh_min_c
```

## Running

```bash
# Automated self-test (ABI + FNV-1a + loopback UDP)
/tmp/lh_min_c --self-test

# Send sample events to 127.0.0.1:19800 (e.g. into tools/lh_udp_sniffer.py)
/tmp/lh_min_c --demo

# Print canonical 64 B parity vectors (C.1 Parametric and C.2 Penetration, 128 hex characters each)
/tmp/lh_min_c --parity-hex
/tmp/lh_min_c --penetration-hex
```
