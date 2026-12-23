/* SPDX-License-Identifier: MIT */
/*
 * nvnet_transport.h -- where the emulated Xbox network card (nvnet.c) sends the Ethernet frames the title transmits,
 * and how frames from the outside get back in.
 *
 * The NIC model only knows "a frame went out" and "a frame came in". A transport carries frames between consoles.
 * Built in: plain UDP on a LAN (nvnet_udp.c, RECOMP_NIC_TRANSPORT=udp). Others (a relay, a tunnel, a pcap bridge) register
 * themselves with xbox_NvnetRegisterTransport() before xbox_NvnetInit() runs (a static initialiser or the first line of main).
 *
 * Rules for a transport:
 *  - wants_link() is called once at start-up. Return 1 to switch the NIC emulation on (link up) and make this the active transport.
 *    The first registered transport that returns 1 wins; with none, the NIC model answers DHCP/ARP locally and only logs the rest.
 *  - start() is called once, after the NIC model is ready (the MAC is available through xbox_NvnetGetMac()).
 *  - tx() is called on the title's thread for every frame it transmits (14..1514 bytes, no FCS). Do not block.
 *  - Frames for the title go to xbox_NvnetInject() from any thread.
 */
#ifndef NVNET_TRANSPORT_H
#define NVNET_TRANSPORT_H
#include <stdint.h>

typedef struct xbox_nic_transport {
    const char *name;
    int  (*wants_link)(void);
    int  (*start)(void);                              /* 0 = ok */
    void (*tx)(const uint8_t *frame, unsigned len);
} xbox_nic_transport;

/* up to 4 transports; returns 0 on success */
int  xbox_NvnetRegisterTransport(const xbox_nic_transport *t);
/* queue a frame for the title's RX ring (thread safe) */
void xbox_NvnetInject(const uint8_t *frame, unsigned len);
/* the virtual router (10.77.0.1): DHCP server and ARP for itself. 1 = consumed (reply in out/olen, olen 0 = none), 0 = not for the router */
int  xbox_NvnetRouter(const uint8_t *frame, unsigned len, const uint8_t client_ip[4], uint8_t *out, unsigned *olen);
/* the address the router hands to this console (10.77.0.<slot+1>) */
void xbox_NvnetClientIp(uint8_t ip[4]);
/* this console's MAC (locally administered, random per install, kept in ste_nic.ini unless overridden); 0 when the emulation is off */
int  xbox_NvnetGetMac(uint8_t mac[6]);
/* environment variable RECOMP_<name>, or the older alias STE_<name> when the first is not set */
const char *xbox_NvnetEnv(const char *name);

/* built-in transport: Ethernet frames in UDP datagrams (nvnet_udp.c) */
const xbox_nic_transport *xbox_NvnetUdpTransport(void);
#endif
