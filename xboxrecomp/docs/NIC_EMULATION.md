<!-- SPDX-License-Identifier: MIT -->
# Network card emulation and System Link

xboxrecomp can emulate the Xbox network card (the nForce NIC at `0xFEF00000`) well enough for a title's XNet stack to start,
get an address and exchange Ethernet frames. That is what Xbox System Link games (LAN play) need. The emulation is **off by default**; a
build that does not set the variables below behaves exactly as before (link down, no NIC page trap).

## What is emulated

| Part | Where | Notes |
|---|---|---|
| PHY link state | `xbox_PhyGetLinkState` (`kernel_xbox.c`) | link up = active + 100 Mbit + full duplex (`0x0B`) when the emulation is on; link down otherwise |
| Factory MAC | `ExQueryNonVolatileSetting` index `0x101` | random, locally administered, kept in `ste_nic.ini` (or `RECOMP_NIC_MAC`) |
| NIC registers, TX/RX descriptor rings, contiguous RX buffers, interrupt + DPC | `nvnet.c` | the title's driver runs unmodified |
| Virtual router `10.77.0.1` | `nvnet.c` | answers DHCP and ARP so XNet start-up completes; hands out `10.77.0.<slot+1>` |
| XNet crypto exports | `kernel_crypto.c`, `kernel_des.c`, `kernel_bignum.c` | DES/3DES (`XcKeyTable`, `XcBlockCrypt`, `XcBlockCryptCBC`, `XcDESKeyParity`) and `XcModExp` (768-bit Diffie-Hellman), only while the emulation is on |
| Transport hook | `nvnet_transport.h` | where transmitted frames go and how received frames come in |
| Built-in UDP transport | `nvnet_udp.c` | Ethernet frames in UDP datagrams on a LAN, broadcast and unicast |

## Turning it on

```
set RECOMP_NIC_TRANSPORT=udp
```
That is all for two consoles on one LAN. It switches the emulation on and reports link up (it implies `RECOMP_ETHERNET_LINK=up`).
Give each console a different `RECOMP_NIC_SLOT` (1 to 4) so they get different addresses.

| Variable | Meaning | Default |
|---|---|---|
| `RECOMP_ETHERNET_LINK` | `up`: emulation on, link up, no transport (frames are only logged) | off |
| `RECOMP_NIC_TRANSPORT` | `udp`: use the built-in UDP transport | none |
| `RECOMP_NIC_UDP_PORT` | UDP port this console listens on | `47475` |
| `RECOMP_NIC_UDP_BIND` | local address to bind | `0.0.0.0` |
| `RECOMP_NIC_UDP_PEERS` | comma list `ip[:port]` of unicast targets; if empty, LAN broadcast | empty |
| `RECOMP_NIC_UDP_BROADCAST` | broadcast address used when no peers are set | `255.255.255.255` |
| `RECOMP_NIC_SLOT` | 1..4, which address the router hands out | `1` |
| `RECOMP_NIC_MAC` | fixed MAC (`aa:bb:cc:dd:ee:ff`, locally administered bit set) | random per install |
| `RECOMP_NIC_TRACE` / `RECOMP_NIC_TRACE_MAX` | log NIC register accesses (logging only) | off |

Every `RECOMP_` name above also accepts the older `STE_` spelling (`STE_ETHERNET_LINK`, `STE_NIC_SLOT`, and so on).

## How to test it

Same PC (loopback), two instances, each with its own port and its own save directory:

```
rem console A
set RECOMP_NIC_TRANSPORT=udp
set RECOMP_NIC_UDP_PORT=47475
set RECOMP_NIC_UDP_BIND=127.0.0.1
set RECOMP_NIC_UDP_PEERS=127.0.0.1:47476
set RECOMP_NIC_SLOT=1
set RECOMP_NIC_MAC=02:aa:00:00:00:01
game.exe

rem console B
set RECOMP_NIC_TRANSPORT=udp
set RECOMP_NIC_UDP_PORT=47476
set RECOMP_NIC_UDP_BIND=127.0.0.1
set RECOMP_NIC_UDP_PEERS=127.0.0.1:47475
set RECOMP_NIC_SLOT=2
set RECOMP_NIC_MAC=02:bb:00:00:00:02
game.exe
```
Two PCs on one LAN: only `RECOMP_NIC_TRANSPORT=udp` and a different `RECOMP_NIC_SLOT` on each. Allow the program through the firewall for
UDP on the chosen port. Look for `[NICUDP] listening` and `[NICEMU]` lines in the log. A title's System Link menu should then find the other console.

The datagram format is `"XNU1"` followed by one Ethernet frame without FCS. It carries what a cable would carry, unencrypted: use it on a trusted LAN only.

## Writing another transport (a relay, a tunnel, a pcap bridge)

Fill an `xbox_nic_transport` (`name`, `wants_link`, `start`, `tx`) and call `xbox_NvnetRegisterTransport()` before `xbox_NvnetInit()` runs.
`tx` receives every frame the title sends; give frames for the title to `xbox_NvnetInject()` from any thread. See `nvnet_transport.h`.

## Credits

Register meanings, descriptor layout and interrupt flow were learned from reading xemu's `hw/xbox/nvnet` (GPL-2.0-or-later) as a behavioural
reference. The code here is our own; no code or register-macro names are copied (checked line by line). DES is the public FIPS 46-3 algorithm
and the big-number routine is a public Montgomery multiplication; both are checked against published test vectors (`tests/`).

## Status

Verified on a Windows build with one title: two instances on loopback join a System Link match over the tunnel transport and over the UDP transport.
Not yet verified on a real LAN between two PCs (planned).
