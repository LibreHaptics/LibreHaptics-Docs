# Przykład 01 — Minimalny klient w C11 (`lh_client.h`)

Najprostszy działający program w czystym **C11** korzystający z jednoplikowego nagłówka [`sdk/c/lh_client.h`](../../sdk/c/lh_client.h).

## Kompilacja (Linux / macOS)

```bash
gcc -std=c11 -Wall -Wextra -Werror -Isdk/c examples/01-minimal-c/main.c -lm -o /tmp/lh_min_c
```

## Uruchomienie

```bash
# Automatyczny self-test (ABI + FNV-1a + loopback UDP)
/tmp/lh_min_c --self-test

# Wysłanie przykładowych zdarzeń na 127.0.0.1:19800 (np. do tools/lh_udp_sniffer.py)
/tmp/lh_min_c --demo

# Wypisanie kanonicznego wektora 64 B (128 znaków hex) do testu parzystości
/tmp/lh_min_c --parity-hex
```
