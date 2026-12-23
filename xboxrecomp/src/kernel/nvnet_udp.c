/* SPDX-License-Identifier: MIT */
/*
 * nvnet_udp.c -- built-in NIC transport: Ethernet frames inside UDP datagrams, for System Link between consoles on one LAN
 * (or on one PC, for tests). No relay, no server, no encryption: it is what a cable and a switch would carry, so use it on a
 * network you trust. Own code.
 *
 * Switch on:   RECOMP_NIC_TRANSPORT=udp   (this also turns the NIC emulation on and reports link up; no need for RECOMP_ETHERNET_LINK)
 * Settings (every RECOMP_ name also accepts the older STE_ spelling):
 *   RECOMP_NIC_UDP_PORT   port this console listens on, default 47475
 *   RECOMP_NIC_UDP_BIND   local address to bind, default 0.0.0.0
 *   RECOMP_NIC_UDP_PEERS  comma list of "ip" or "ip:port" unicast targets. Default: broadcast on the LAN (see below).
 *                         Use it for two instances on one PC (each its own port, e.g. 127.0.0.1:47476) or across routed networks.
 *   RECOMP_NIC_UDP_BROADCAST  broadcast address to use when no peers are given, default 255.255.255.255 (use your subnet's directed
 *                         broadcast, e.g. 192.168.1.255, if the limited broadcast leaves the wrong adapter)
 *   RECOMP_NIC_SLOT       1..4: the address the built-in router gives this console (10.77.0.<slot+1>); give each console a different one
 *   RECOMP_NIC_MAC        optional fixed MAC (aa:bb:... with the locally-administered bit set), else random per install
 *
 * Behaviour: a frame the title sends is first offered to the virtual router (DHCP and ARP for 10.77.0.1 are answered locally).
 * Anything else goes out as one datagram "XNU1" + frame. Frames to a MAC we have already heard from go to that sender only;
 * broadcast, multicast and unknown destinations go to every peer (or the broadcast address). Datagrams we receive are handed to the
 * title unless they carry our own MAC as source (our own broadcast coming back).
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "nvnet_transport.h"

#pragma comment(lib, "ws2_32.lib")
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

#define UDP_MAGIC0 'X'
#define UDP_MAGIC1 'N'
#define UDP_MAGIC2 'U'
#define UDP_MAGIC3 '1'
#define MAX_PEERS 8
#define MAX_LEARNED 16
#define MAX_FRAME 1600

static SOCKET s_sock = INVALID_SOCKET;
static struct sockaddr_in s_peers[MAX_PEERS];
static int s_npeers;
static struct sockaddr_in s_bcast;
static int s_use_bcast;
static uint8_t s_mac[6];
static struct { uint8_t mac[6]; struct sockaddr_in from; int used; } s_learn[MAX_LEARNED];
static CRITICAL_SECTION s_lock;
static unsigned s_tx, s_rx, s_drop;

static int udp_wants_link(void)
{
    const char *t = xbox_NvnetEnv("NIC_TRANSPORT");
    return t && !_stricmp(t, "udp");
}

static void learn(const uint8_t *mac, const struct sockaddr_in *from)
{
    int i, free_i = -1;
    EnterCriticalSection(&s_lock);
    for (i = 0; i < MAX_LEARNED; i++) {
        if (s_learn[i].used && !memcmp(s_learn[i].mac, mac, 6)) { s_learn[i].from = *from; LeaveCriticalSection(&s_lock); return; }
        if (!s_learn[i].used && free_i < 0) free_i = i;
    }
    if (free_i < 0) free_i = 0;   /* table full: replace the first entry */
    memcpy(s_learn[free_i].mac, mac, 6); s_learn[free_i].from = *from; s_learn[free_i].used = 1;
    LeaveCriticalSection(&s_lock);
}

static int lookup(const uint8_t *mac, struct sockaddr_in *to)
{
    int i, found = 0;
    EnterCriticalSection(&s_lock);
    for (i = 0; i < MAX_LEARNED; i++)
        if (s_learn[i].used && !memcmp(s_learn[i].mac, mac, 6)) { *to = s_learn[i].from; found = 1; break; }
    LeaveCriticalSection(&s_lock);
    return found;
}

static void send_dgram(const struct sockaddr_in *to, const uint8_t *frame, unsigned n)
{
    uint8_t buf[MAX_FRAME + 4];
    if (n > MAX_FRAME) return;
    buf[0] = UDP_MAGIC0; buf[1] = UDP_MAGIC1; buf[2] = UDP_MAGIC2; buf[3] = UDP_MAGIC3;
    memcpy(buf + 4, frame, n);
    sendto(s_sock, (const char *)buf, (int)(n + 4), 0, (const struct sockaddr *)to, sizeof *to);
}

static void udp_tx(const uint8_t *f, unsigned n)
{
    struct sockaddr_in to;
    int i;
    if (s_sock == INVALID_SOCKET || n < 14 || n > MAX_FRAME) return;
    {   /* DHCP / ARP for the router are answered here, like a switch with a router on it */
        uint8_t r[640], cip[4]; unsigned rl = 0;
        xbox_NvnetClientIp(cip);
        if (xbox_NvnetRouter(f, n, cip, r, &rl)) { if (rl) xbox_NvnetInject(r, rl); return; }
    }
    s_tx++;
    if (!(f[0] & 1) && lookup(f, &to)) { send_dgram(&to, f, n); return; }   /* known unicast destination */
    if (s_npeers) { for (i = 0; i < s_npeers; i++) send_dgram(&s_peers[i], f, n); }
    else if (s_use_bcast) send_dgram(&s_bcast, f, n);
}

static DWORD WINAPI udp_rx_thread(LPVOID arg)
{
    uint8_t buf[MAX_FRAME + 4];
    (void)arg;
    for (;;) {
        struct sockaddr_in from; int fl = (int)sizeof from, n;
        n = recvfrom(s_sock, (char *)buf, (int)sizeof buf, 0, (struct sockaddr *)&from, &fl);
        if (n == SOCKET_ERROR) { if (WSAGetLastError() == WSAECONNRESET) continue; if (s_sock == INVALID_SOCKET) break; Sleep(5); continue; }
        if (n < 4 + 14 || buf[0] != UDP_MAGIC0 || buf[1] != UDP_MAGIC1 || buf[2] != UDP_MAGIC2 || buf[3] != UDP_MAGIC3) { s_drop++; continue; }
        if (!memcmp(buf + 4 + 6, s_mac, 6)) continue;            /* our own broadcast */
        learn(buf + 4 + 6, &from);
        s_rx++;
        xbox_NvnetInject(buf + 4, (unsigned)(n - 4));
    }
    return 0;
}

static int parse_peer(const char *s, struct sockaddr_in *out, unsigned dflt_port)
{
    char host[64]; unsigned port = dflt_port; const char *c = strchr(s, ':');
    size_t l = c ? (size_t)(c - s) : strlen(s);
    if (l == 0 || l >= sizeof host) return 0;
    memcpy(host, s, l); host[l] = 0;
    if (c) port = (unsigned)atoi(c + 1);
    memset(out, 0, sizeof *out);
    out->sin_family = AF_INET; out->sin_port = htons((u_short)port);
    return InetPtonA(AF_INET, host, &out->sin_addr) == 1;
}

static int udp_start(void)
{
    WSADATA wd; struct sockaddr_in me; unsigned port = 47475; const char *e; BOOL yes = TRUE; HANDLE th;
    if (WSAStartup(MAKEWORD(2, 2), &wd)) { fprintf(stderr, "  [NICUDP] WSAStartup failed\n"); return 1; }
    InitializeCriticalSection(&s_lock);
    if (!xbox_NvnetGetMac(s_mac)) { fprintf(stderr, "  [NICUDP] NIC emulation not active\n"); return 1; }
    e = xbox_NvnetEnv("NIC_UDP_PORT"); if (e && atoi(e) > 0 && atoi(e) < 65536) port = (unsigned)atoi(e);
    s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_sock == INVALID_SOCKET) { fprintf(stderr, "  [NICUDP] socket failed (%d)\n", WSAGetLastError()); return 1; }
    setsockopt(s_sock, SOL_SOCKET, SO_BROADCAST, (const char *)&yes, sizeof yes);
    {   DWORD off = 0; DWORD ret; WSAIoctl(s_sock, SIO_UDP_CONNRESET, &off, sizeof off, NULL, 0, &ret, NULL, NULL); }   /* no WSAECONNRESET on ICMP unreachable */
    memset(&me, 0, sizeof me); me.sin_family = AF_INET; me.sin_port = htons((u_short)port); me.sin_addr.s_addr = htonl(INADDR_ANY);
    e = xbox_NvnetEnv("NIC_UDP_BIND"); if (e && *e) InetPtonA(AF_INET, e, &me.sin_addr);
    if (bind(s_sock, (struct sockaddr *)&me, sizeof me)) { fprintf(stderr, "  [NICUDP] bind port %u failed (%d)\n", port, WSAGetLastError()); closesocket(s_sock); s_sock = INVALID_SOCKET; return 1; }
    e = xbox_NvnetEnv("NIC_UDP_PEERS");
    if (e && *e) {
        char list[512], *tok, *ctx = NULL;
        strncpy(list, e, sizeof list - 1); list[sizeof list - 1] = 0;
        for (tok = strtok_s(list, ", ", &ctx); tok && s_npeers < MAX_PEERS; tok = strtok_s(NULL, ", ", &ctx))
            if (parse_peer(tok, &s_peers[s_npeers], port)) s_npeers++; else fprintf(stderr, "  [NICUDP] bad peer '%s' ignored\n", tok);
    }
    if (!s_npeers) {
        const char *b = xbox_NvnetEnv("NIC_UDP_BROADCAST");
        s_use_bcast = parse_peer(b && *b ? b : "255.255.255.255", &s_bcast, port);
    }
    th = CreateThread(NULL, 0, udp_rx_thread, NULL, 0, NULL); if (th) CloseHandle(th);
    fprintf(stderr, "  [NICUDP] listening on port %u, %s\n", port, s_npeers ? "unicast peers" : "LAN broadcast");
    fflush(stderr);
    return 0;
}

static const xbox_nic_transport k_udp = { "udp", udp_wants_link, udp_start, udp_tx };
const xbox_nic_transport *xbox_NvnetUdpTransport(void) { return &k_udp; }
