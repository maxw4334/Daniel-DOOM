//
// Copyright(C) 2005-2014 Simon Howard
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//     Networking module which uses SDL_net
//

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "doomtype.h"
#include "i_system.h"
#include "m_argv.h"
#include "m_misc.h"
#include "net_defs.h"
#include "net_io.h"
#include "net_packet.h"
#include "net_sdl.h"
#include "z_zone.h"

//
// NETWORKING
//


#ifndef DISABLE_SDL2NET


#include <SDL_net.h>

#define DEFAULT_PORT 2342

static boolean initted = false;
static int port = DEFAULT_PORT;
static UDPsocket udpsocket;
static UDPpacket *recvpacket;

typedef struct
{
    net_addr_t net_addr;
    IPaddress sdl_addr;
} addrpair_t;

static addrpair_t **addr_table;
static int addr_table_size = -1;

// Initializes the address table

static void NET_SDL_InitAddrTable(void)
{
    addr_table_size = 16;

    addr_table = Z_Malloc(sizeof(addrpair_t *) * addr_table_size,
                          PU_STATIC, 0);
    memset(addr_table, 0, sizeof(addrpair_t *) * addr_table_size);
}

static boolean AddressesEqual(IPaddress *a, IPaddress *b)
{
    return a->host == b->host
        && a->port == b->port;
}

// Finds an address by searching the table.  If the address is not found,
// it is added to the table.

static net_addr_t *NET_SDL_FindAddress(IPaddress *addr)
{
    addrpair_t *new_entry;
    int empty_entry = -1;
    int i;

    if (addr_table_size < 0)
    {
        NET_SDL_InitAddrTable();
    }

    for (i=0; i<addr_table_size; ++i)
    {
        if (addr_table[i] != NULL
         && AddressesEqual(addr, &addr_table[i]->sdl_addr))
        {
            return &addr_table[i]->net_addr;
        }

        if (empty_entry < 0 && addr_table[i] == NULL)
            empty_entry = i;
    }

    // Was not found in list.  We need to add it.

    // Is there any space in the table? If not, increase the table size

    if (empty_entry < 0)
    {
        addrpair_t **new_addr_table;
        int new_addr_table_size;

        // after reallocing, we will add this in as the first entry
        // in the new block of memory

        empty_entry = addr_table_size;
        
        // allocate a new array twice the size, init to 0 and copy 
        // the existing table in.  replace the old table.

        new_addr_table_size = addr_table_size * 2;
        new_addr_table = Z_Malloc(sizeof(addrpair_t *) * new_addr_table_size,
                                  PU_STATIC, 0);
        memset(new_addr_table, 0, sizeof(addrpair_t *) * new_addr_table_size);
        memcpy(new_addr_table, addr_table, 
               sizeof(addrpair_t *) * addr_table_size);
        Z_Free(addr_table);
        addr_table = new_addr_table;
        addr_table_size = new_addr_table_size;
    }

    // Add a new entry
    
    new_entry = Z_Malloc(sizeof(addrpair_t), PU_STATIC, 0);

    new_entry->sdl_addr = *addr;
    new_entry->net_addr.refcount = 0;
    new_entry->net_addr.handle = &new_entry->sdl_addr;
    new_entry->net_addr.module = &net_sdl_module;

    addr_table[empty_entry] = new_entry;

    return &new_entry->net_addr;
}

static void NET_SDL_FreeAddress(net_addr_t *addr)
{
    int i;
    
    for (i=0; i<addr_table_size; ++i)
    {
        if (addr == &addr_table[i]->net_addr)
        {
            Z_Free(addr_table[i]);
            addr_table[i] = NULL;
            return;
        }
    }

    I_Error("NET_SDL_FreeAddress: Attempted to remove an unused address!");
}

static boolean NET_SDL_InitClient(void)
{
    int p;

    if (initted)
        return true;

    //!
    // @category net
    // @arg <n>
    //
    // Use the specified UDP port for communications, instead of 
    // the default (2342).
    //

    p = M_CheckParmWithArgs("-port", 1);
    if (p > 0)
        port = atoi(myargv[p+1]);

    SDLNet_Init();

    udpsocket = SDLNet_UDP_Open(0);

    if (udpsocket == NULL)
    {
        I_Error("NET_SDL_InitClient: Unable to open a socket!");
    }
    
    recvpacket = SDLNet_AllocPacket(1500);

#ifdef DROP_PACKETS
    srand(time(NULL));
#endif

    initted = true;

    return true;
}

static boolean NET_SDL_InitServer(void)
{
    int p;

    if (initted)
        return true;

    p = M_CheckParmWithArgs("-port", 1);
    if (p > 0)
        port = atoi(myargv[p+1]);

    SDLNet_Init();

    udpsocket = SDLNet_UDP_Open(port);

    if (udpsocket == NULL)
    {
        I_Error("NET_SDL_InitServer: Unable to bind to port %i", port);
    }

    recvpacket = SDLNet_AllocPacket(1500);
#ifdef DROP_PACKETS
    srand(time(NULL));
#endif

    initted = true;

    return true;
}

static void NET_SDL_SendPacket(net_addr_t *addr, net_packet_t *packet)
{
    UDPpacket sdl_packet;
    IPaddress ip;
   
    if (addr == &net_broadcast_addr)
    {
        SDLNet_ResolveHost(&ip, NULL, port);
        ip.host = INADDR_BROADCAST;
    }
    else
    {
        ip = *((IPaddress *) addr->handle);
    }

#if 0
    {
        static int this_second_sent = 0;
        static int lasttime;

        this_second_sent += packet->len + 64;

        if (I_GetTime() - lasttime > TICRATE)
        {
            printf("%i bytes sent in the last second\n", this_second_sent);
            lasttime = I_GetTime();
            this_second_sent = 0;
        }
    }
#endif

#ifdef DROP_PACKETS
    if ((rand() % 4) == 0)
        return;
#endif

    sdl_packet.channel = 0;
    sdl_packet.data = packet->data;
    sdl_packet.len = packet->len;
    sdl_packet.address = ip;

    if (!SDLNet_UDP_Send(udpsocket, -1, &sdl_packet))
    {
        I_Error("NET_SDL_SendPacket: Error transmitting packet: %s",
                SDLNet_GetError());
    }
}

static boolean NET_SDL_RecvPacket(net_addr_t **addr, net_packet_t **packet)
{
    int result;

    result = SDLNet_UDP_Recv(udpsocket, recvpacket);

    if (result < 0)
    {
        I_Error("NET_SDL_RecvPacket: Error receiving packet: %s",
                SDLNet_GetError());
    }

    // no packets received

    if (result == 0)
        return false;

    // Put the data into a new packet structure

    *packet = NET_NewPacket(recvpacket->len);
    memcpy((*packet)->data, recvpacket->data, recvpacket->len);
    (*packet)->len = recvpacket->len;

    // Address

    *addr = NET_SDL_FindAddress(&recvpacket->address);

    return true;
}

void NET_SDL_AddrToString(net_addr_t *addr, char *buffer, int buffer_len)
{
    IPaddress *ip;
    uint32_t host;
    uint16_t port;

    ip = (IPaddress *) addr->handle;
    host = SDLNet_Read32(&ip->host);
    port = SDLNet_Read16(&ip->port);

    M_snprintf(buffer, buffer_len, "%i.%i.%i.%i",
               (host >> 24) & 0xff, (host >> 16) & 0xff,
               (host >> 8) & 0xff, host & 0xff);

    // If we are using the default port we just need to show the IP address,
    // but otherwise we need to include the port. This is important because
    // we use the string representation in the setup tool to provided an
    // address to connect to.
    if (port != DEFAULT_PORT)
    {
        char portbuf[10];
        M_snprintf(portbuf, sizeof(portbuf), ":%i", port);
        M_StringConcat(buffer, portbuf, buffer_len);
    }
}

net_addr_t *NET_SDL_ResolveAddress(const char *address)
{
    IPaddress ip;
    char *addr_hostname;
    int addr_port;
    int result;
    char *colon;

    colon = strchr(address, ':');

    addr_hostname = M_StringDuplicate(address);
    if (colon != NULL)
    {
	addr_hostname[colon - address] = '\0';
	addr_port = atoi(colon + 1);
    }
    else
    {
	addr_port = port;
    }
    
    result = SDLNet_ResolveHost(&ip, addr_hostname, addr_port);

    free(addr_hostname);

    if (result)
    {
        // unable to resolve

        return NULL;
    }
    else
    {
        return NET_SDL_FindAddress(&ip);
    }
}

boolean NET_SDL_LocalAddress(char *buffer, int buffer_len)
{
    return false;
}

// Complete module

net_module_t net_sdl_module =
{
    NET_SDL_InitClient,
    NET_SDL_InitServer,
    NET_SDL_SendPacket,
    NET_SDL_RecvPacket,
    NET_SDL_AddrToString,
    NET_SDL_FreeAddress,
    NET_SDL_ResolveAddress,
};


#elif !defined(__EMSCRIPTEN__) // DISABLE_SDL2NET

// [Daniel DOOM] The same module on the operating system's own UDP
// sockets (Winsock on Windows, BSD sockets elsewhere), so the Windows,
// ARM64 and Android builds play over a LAN without SDL_net.

#ifdef _WIN32
// Windows' headers have a boolean of their own
#define boolean win32_boolean
#include <winsock2.h>
#include <ws2tcpip.h>
#undef boolean
#define CLOSESOCKET closesocket
#define SOCKERR WSAGetLastError()
#else
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int SOCKET;
#define INVALID_SOCKET (-1)
#define CLOSESOCKET close
#define SOCKERR errno
#endif

#define DEFAULT_PORT 2342

static boolean initted = false;
static int port = DEFAULT_PORT;
static SOCKET sock = INVALID_SOCKET;

typedef struct
{
    net_addr_t net_addr;
    uint32_t host;      // network order
    uint16_t port;      // network order
} addrentry_t;

static addrentry_t **addr_table;
static int addr_table_size;

static net_addr_t *FindAddress(uint32_t host, uint16_t aport)
{
    int i, empty = -1;
    addrentry_t *e;

    for (i = 0; i < addr_table_size; ++i)
    {
        if (addr_table[i] != NULL && addr_table[i]->host == host
         && addr_table[i]->port == aport)
        {
            return &addr_table[i]->net_addr;
        }
        if (empty < 0 && addr_table[i] == NULL)
        {
            empty = i;
        }
    }
    if (empty < 0)
    {
        const int n = addr_table_size ? addr_table_size * 2 : 16;

        addr_table = realloc(addr_table, n * sizeof(*addr_table));
        memset(addr_table + addr_table_size, 0,
               (n - addr_table_size) * sizeof(*addr_table));
        empty = addr_table_size;
        addr_table_size = n;
    }
    e = calloc(1, sizeof(*e));
    e->host = host;
    e->port = aport;
    e->net_addr.refcount = 0;
    e->net_addr.handle = e;
    e->net_addr.module = &net_sdl_module;
    addr_table[empty] = e;
    return &e->net_addr;
}

static void NET_SDL_FreeAddress(net_addr_t *addr)
{
    int i;

    for (i = 0; i < addr_table_size; ++i)
    {
        if (addr_table[i] != NULL && addr == &addr_table[i]->net_addr)
        {
            free(addr_table[i]);
            addr_table[i] = NULL;
            return;
        }
    }
    I_Error("NET_SDL_FreeAddress: Attempted to remove an unused address!");
}

static boolean OpenSocket(int bind_port)
{
    struct sockaddr_in sa;
    int yes = 1;

#ifdef _WIN32
    if (!initted)
    {
        WSADATA wsa;

        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
        {
            return false;
        }
    }
#endif
    sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET)
    {
        return false;
    }
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, (const char *) &yes, sizeof(yes));
#ifdef _WIN32
    {
        u_long nb = 1;

        ioctlsocket(sock, FIONBIO, &nb);
    }
#else
    fcntl(sock, F_SETFL, fcntl(sock, F_GETFL, 0) | O_NONBLOCK);
#endif
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    sa.sin_port = htons((uint16_t) bind_port);
    if (bind(sock, (struct sockaddr *) &sa, sizeof(sa)) != 0)
    {
        CLOSESOCKET(sock);
        sock = INVALID_SOCKET;
        return false;
    }
    initted = true;
    return true;
}

static int PortParm(void)
{
    int p;

    p = M_CheckParmWithArgs("-port", 1);
    if (p > 0)
    {
        port = atoi(myargv[p + 1]);
    }
    return port;
}

static boolean NET_SDL_InitClient(void)
{
    if (initted)
    {
        return true;
    }
    PortParm();
    if (!OpenSocket(0))
    {
        I_Error("NET_SDL_InitClient: Unable to open a socket!");
    }
    return true;
}

static boolean NET_SDL_InitServer(void)
{
    if (initted)
    {
        return true;
    }
    if (!OpenSocket(PortParm()))
    {
        I_Error("NET_SDL_InitServer: Unable to bind to port %i", port);
    }
    return true;
}

#ifndef _WIN32
// 255.255.255.255 leaves by one network only, which on a phone may be the
// mobile one, or not the hotspot it runs: every network's own broadcast
// address as well.
static void BroadcastEverywhere(const net_packet_t *packet)
{
    struct ifaddrs *list, *i;

    if (getifaddrs(&list) != 0)
    {
        return;
    }
    for (i = list; i != NULL; i = i->ifa_next)
    {
        if (i->ifa_addr != NULL && i->ifa_addr->sa_family == AF_INET
         && (i->ifa_flags & IFF_UP) && (i->ifa_flags & IFF_BROADCAST)
         && i->ifa_broadaddr != NULL)
        {
            struct sockaddr_in sa = *(struct sockaddr_in *) i->ifa_broadaddr;

            sa.sin_port = htons((uint16_t) port);
            sendto(sock, (const char *) packet->data, packet->len, 0,
                   (struct sockaddr *) &sa, sizeof(sa));
        }
    }
    freeifaddrs(list);
}
#endif

static void NET_SDL_SendPacket(net_addr_t *addr, net_packet_t *packet)
{
    struct sockaddr_in sa;

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    if (addr == &net_broadcast_addr)
    {
        sa.sin_addr.s_addr = htonl(INADDR_BROADCAST);
        sa.sin_port = htons((uint16_t) port);
#ifndef _WIN32
        BroadcastEverywhere(packet);
#endif
    }
    else
    {
        const addrentry_t *e = addr->handle;

        sa.sin_addr.s_addr = e->host;
        sa.sin_port = e->port;
    }
    // a lost datagram is like a dropped packet: the protocol resends
    sendto(sock, (const char *) packet->data, packet->len, 0,
           (struct sockaddr *) &sa, sizeof(sa));
}

static boolean NET_SDL_RecvPacket(net_addr_t **addr, net_packet_t **packet)
{
    static byte buf[1500];
    struct sockaddr_in sa;
    socklen_t salen = sizeof(sa);
    int n;

    for (;;)
    {
        n = recvfrom(sock, (char *) buf, sizeof(buf), 0,
                     (struct sockaddr *) &sa, &salen);
        if (n >= 0)
        {
            break;
        }
        {
            const int e = SOCKERR;

#ifdef _WIN32
            if (e == WSAECONNRESET)
            {
                continue;   // a closed port answered an earlier send
            }
            if (e == WSAEWOULDBLOCK)
            {
                return false;
            }
#else
            if (e == ECONNREFUSED || e == EINTR)
            {
                continue;
            }
            if (e == EAGAIN || e == EWOULDBLOCK)
            {
                return false;
            }
#endif
        }
        I_Error("NET_SDL_RecvPacket: Error receiving packet: %d", SOCKERR);
    }
    *packet = NET_NewPacket(n);
    memcpy((*packet)->data, buf, n);
    (*packet)->len = n;
    *addr = FindAddress(sa.sin_addr.s_addr, sa.sin_port);
    return true;
}

void NET_SDL_AddrToString(net_addr_t *addr, char *buffer, int buffer_len)
{
    const addrentry_t *e = addr->handle;
    const uint32_t host = ntohl(e->host);
    const int p = ntohs(e->port);

    M_snprintf(buffer, buffer_len, "%i.%i.%i.%i",
               (host >> 24) & 0xff, (host >> 16) & 0xff,
               (host >> 8) & 0xff, host & 0xff);
    if (p != DEFAULT_PORT)
    {
        char portbuf[10];

        M_snprintf(portbuf, sizeof(portbuf), ":%i", p);
        M_StringConcat(buffer, portbuf, buffer_len);
    }
}

net_addr_t *NET_SDL_ResolveAddress(const char *address)
{
    struct addrinfo hints, *res = NULL;
    char *host = M_StringDuplicate(address);
    char *colon = strchr(host, ':');
    int p = port;
    uint32_t ip;

#ifdef _WIN32
    if (!initted)
    {
        WSADATA wsa;

        WSAStartup(MAKEWORD(2, 2), &wsa);
    }
#endif
    if (colon != NULL)
    {
        *colon = '\0';
        p = atoi(colon + 1);
    }
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL)
    {
        free(host);
        return NULL;
    }
    ip = ((struct sockaddr_in *) res->ai_addr)->sin_addr.s_addr;
    freeaddrinfo(res);
    free(host);
    return FindAddress(ip, htons((uint16_t) p));
}

boolean NET_SDL_LocalAddress(char *buffer, int buffer_len)
{
    struct sockaddr_in sa;
    socklen_t salen = sizeof(sa);
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    boolean ok = false;

    if (s == INVALID_SOCKET)
    {
        return false;
    }
    // "connecting" a datagram socket sends nothing; it only picks the
    // network, and with it this machine's address there
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(0xc0000201);     // 192.0.2.1, nobody's
    sa.sin_port = htons(DEFAULT_PORT);
    if (connect(s, (struct sockaddr *) &sa, sizeof(sa)) == 0
     && getsockname(s, (struct sockaddr *) &sa, &salen) == 0)
    {
        const uint32_t host = ntohl(sa.sin_addr.s_addr);

        M_snprintf(buffer, buffer_len, "%i.%i.%i.%i",
                   (host >> 24) & 0xff, (host >> 16) & 0xff,
                   (host >> 8) & 0xff, host & 0xff);
        ok = host != 0;
    }
    CLOSESOCKET(s);
    return ok;
}

net_module_t net_sdl_module =
{
    NET_SDL_InitClient,
    NET_SDL_InitServer,
    NET_SDL_SendPacket,
    NET_SDL_RecvPacket,
    NET_SDL_AddrToString,
    NET_SDL_FreeAddress,
    NET_SDL_ResolveAddress,
};

#else // DISABLE_SDL2NET

// no-op implementation


static boolean NET_NULL_InitClient(void)
{
    return false;
}


static boolean NET_NULL_InitServer(void)
{
    return false;
}


static void NET_NULL_SendPacket(net_addr_t *addr, net_packet_t *packet)
{
}


static boolean NET_NULL_RecvPacket(net_addr_t **addr, net_packet_t **packet)
{
    return false;
}


static void NET_NULL_AddrToString(net_addr_t *addr, char *buffer, int buffer_len)
{

}


static void NET_NULL_FreeAddress(net_addr_t *addr)
{
}


net_addr_t *NET_NULL_ResolveAddress(const char *address)
{
    return NULL;
}


boolean NET_SDL_LocalAddress(char *buffer, int buffer_len)
{
    return false;
}


net_module_t net_sdl_module =
{
    NET_NULL_InitClient,
    NET_NULL_InitServer,
    NET_NULL_SendPacket,
    NET_NULL_RecvPacket,
    NET_NULL_AddrToString,
    NET_NULL_FreeAddress,
    NET_NULL_ResolveAddress,
};


#endif // DISABLE_SDL2NET
