/*
 * Copyright (C) 2026 Hattozo
 *
 * This file is part of noobWarrior.
 *
 * noobWarrior is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 *
 * noobWarrior is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with noobWarrior; if not, see
 * <https://www.gnu.org/licenses/>.
 */
// === noobWarrior ===
// File: Net.cpp
// Started by: Hattozo
// Started on: 12/2/2026
// Description: bionic sockets on Winsock. Linux and Windows agree on the
//              sockaddr layouts but not on AF_INET6, socket option numbers,
//              addrinfo flags or errno values, which are translated here.
//              NW_EMU_HOST_SUFFIXES (comma separated) resolves matching hosts to
//              127.0.0.1, and NW_EMU_HTTP_PORT / NW_EMU_HTTPS_PORT move
//              loopback connections on ports 80 / 443 to the emulator.
#include "Bionic.h"
#include "Fd.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <ifaddrs.h>
#include <net/if.h>
#ifdef __APPLE__
#include <net/if_types.h>
#endif
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <cstring>
#include <string>
#include <vector>

using namespace NoobWarrior::Android;

namespace {

constexpr int L_AF_INET6 = 10, L_SOCK_NONBLOCK = 04000, L_SOCK_TYPE_MASK = 0xf;
constexpr int L_EINPROGRESS = 115;

#ifdef _WIN32
using SockLen = int;

struct WsaInit {
    WsaInit() {
        WSADATA d;
        WSAStartup(MAKEWORD(2, 2), &d);
    }
} sWsaInit;
#else
using SOCKET = int;
using SockLen = socklen_t;
constexpr SOCKET INVALID_SOCKET = -1;
int closesocket(SOCKET s) { return ::close(s); }
int WSAGetLastError() { return errno; }
int ioctlsocket(SOCKET s, unsigned long request, u_long *value) {
    int v = (int)*value;
    int r = ::ioctl(s, request, &v);
    *value = (u_long)v;
    return r;
}
int _stricmp(const char *a, const char *b) { return strcasecmp(a, b); }
constexpr int WSAEWOULDBLOCK = EWOULDBLOCK;
constexpr int WSAEINPROGRESS = EINPROGRESS;
constexpr int WSAEALREADY = EALREADY;
constexpr int WSAENOTSOCK = ENOTSOCK;
constexpr int WSAEMSGSIZE = EMSGSIZE;
constexpr int WSAEAFNOSUPPORT = EAFNOSUPPORT;
constexpr int WSAEADDRINUSE = EADDRINUSE;
constexpr int WSAEADDRNOTAVAIL = EADDRNOTAVAIL;
constexpr int WSAENETDOWN = ENETDOWN;
constexpr int WSAENETUNREACH = ENETUNREACH;
constexpr int WSAECONNABORTED = ECONNABORTED;
constexpr int WSAECONNRESET = ECONNRESET;
constexpr int WSAENOBUFS = ENOBUFS;
constexpr int WSAEISCONN = EISCONN;
constexpr int WSAENOTCONN = ENOTCONN;
constexpr int WSAETIMEDOUT = ETIMEDOUT;
constexpr int WSAECONNREFUSED = ECONNREFUSED;
constexpr int WSAEHOSTUNREACH = EHOSTUNREACH;
constexpr int WSAEACCES = EACCES;
constexpr int WSAEINVAL = EINVAL;
constexpr int WSAEFAULT = EFAULT;
constexpr int WSAEINTR = EINTR;
#endif

constexpr int L_AF_NETLINK = 16;

struct NetInterface {
    unsigned index = 0;
    std::string name;
    short flags = 0;
    in_addr address{};
    uint8_t prefix = 0;
};

// Linux-style names let WebRTC guess the adapter type.
#ifdef _WIN32
std::vector<NetInterface> ListInterfaces() {
    std::vector<NetInterface> out;
    ULONG size = 16 * 1024;
    std::vector<uint8_t> buf(size);
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG r = GetAdaptersAddresses(AF_INET, flags, nullptr, (IP_ADAPTER_ADDRESSES *)buf.data(), &size);
    if (r == ERROR_BUFFER_OVERFLOW) {
        buf.resize(size);
        r = GetAdaptersAddresses(AF_INET, flags, nullptr, (IP_ADAPTER_ADDRESSES *)buf.data(), &size);
    }
    if (r != NO_ERROR)
        return out;
    for (auto *a = (IP_ADAPTER_ADDRESSES *)buf.data(); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp)
            continue;
        const bool loopback = a->IfType == IF_TYPE_SOFTWARE_LOOPBACK;
        for (auto *u = a->FirstUnicastAddress; u; u = u->Next) {
            if (u->Address.lpSockaddr->sa_family != AF_INET)
                continue;
            NetInterface i;
            i.index = a->IfIndex;
            i.name = (loopback ? "lo" : a->IfType == IF_TYPE_IEEE80211 ? "wlan" : "eth") + std::to_string(a->IfIndex);
            i.flags = loopback ? 0x49 : 0x1043;  // up and running, plus loopback or broadcast/multicast
            i.address = ((sockaddr_in *)u->Address.lpSockaddr)->sin_addr;
            i.prefix = u->OnLinkPrefixLength;
            out.push_back(i);
        }
    }
    return out;
}
#else
std::vector<NetInterface> ListInterfaces() {
    std::vector<NetInterface> out;
    ifaddrs *list = nullptr;
    if (getifaddrs(&list) != 0)
        return out;
    for (ifaddrs *a = list; a; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || !(a->ifa_flags & IFF_UP) || !(a->ifa_flags & IFF_RUNNING))
            continue;
        const bool loopback = a->ifa_flags & IFF_LOOPBACK;
        NetInterface i;
        i.index = if_nametoindex(a->ifa_name);
        const bool wifi = !loopback && (!strncmp(a->ifa_name, "wl", 2) ||
            (!strncmp(a->ifa_name, "en", 2) && a->ifa_name[2] == '0'));
        i.name = (loopback ? "lo" : wifi ? "wlan" : "eth") + std::to_string(i.index);
        i.flags = loopback ? 0x49 : 0x1043;
        i.address = ((sockaddr_in *)a->ifa_addr)->sin_addr;
        if (a->ifa_netmask)
            i.prefix = (uint8_t)__builtin_popcount(((sockaddr_in *)a->ifa_netmask)->sin_addr.s_addr);
        out.push_back(i);
    }
    freeifaddrs(list);
    return out;
}
#endif

void Append(std::vector<uint8_t> &out, const void *p, size_t n) {
    out.insert(out.end(), (const uint8_t *)p, (const uint8_t *)p + n);
}

// WebRTC lists interfaces with this netlink request.
std::vector<uint8_t> NetlinkAddressDump(uint32_t seq) {
    std::vector<uint8_t> out;
    for (const NetInterface &i : ListInterfaces()) {
        const uint32_t header[4] = {16 + 8 + 2 * 8, 20 | (2u << 16), seq, 0};  // RTM_NEWADDR, NLM_F_MULTI
        const uint8_t ifa[8] = {AF_INET, i.prefix, 0, (uint8_t)(i.flags & 0x8 ? 254 : 0)};
        Append(out, header, sizeof(header));
        Append(out, ifa, 4);
        Append(out, &i.index, 4);
        for (uint16_t type : {1, 2}) {  // IFA_ADDRESS, IFA_LOCAL
            const uint16_t attr[2] = {8, type};
            Append(out, attr, sizeof(attr));
            Append(out, &i.address, 4);
        }
    }
    const uint32_t done[5] = {20, 3 | (2u << 16), seq, 0, 0};  // NLMSG_DONE
    Append(out, done, sizeof(done));
    return out;
}

// Winsock has no netlink. A loopback UDP socket sending to itself stands in, so replies wake poll.
SOCKET NetlinkSocket() {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    SockLen len = sizeof(a);
    if (s == INVALID_SOCKET || bind(s, (sockaddr *)&a, len) != 0 || getsockname(s, (sockaddr *)&a, &len) != 0 ||
        connect(s, (sockaddr *)&a, len) != 0) {
        if (s != INVALID_SOCKET)
            closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

bool IsNetlink(int fd) {
    VirtualFile vf;
    return LookupVirtual(fd, &vf) && vf.family == L_AF_NETLINK;
}

int ToHostFamily(int f) { return f == L_AF_INET6 ? AF_INET6 : f; }
int ToLinuxFamily(int f) { return f == AF_INET6 ? L_AF_INET6 : f; }

int ToHostAddr(const void *addr, unsigned len, sockaddr_storage &out) {
    memset(&out, 0, sizeof(out));
    if (!addr)
        return 0;
    memcpy(&out, addr, std::min<size_t>(len, sizeof(out)));
#ifdef _WIN32
    out.ss_family = (ADDRESS_FAMILY)ToHostFamily(((const uint16_t *)addr)[0]);
#else
    out.ss_family = (sa_family_t)ToHostFamily(((const uint16_t *)addr)[0]);
#ifdef __APPLE__
    out.ss_len = (uint8_t)std::min<size_t>(len, sizeof(out));
#endif
#endif
    return (int)len;
}

void ToLinuxAddr(const sockaddr_storage &in, int inLen, void *addr, unsigned *len) {
    if (!addr || !len)
        return;
    sockaddr_storage tmp = in;
    ((uint16_t *)&tmp)[0] = (uint16_t)ToLinuxFamily(in.ss_family);
    unsigned c = std::min<unsigned>(*len, (unsigned)inLen);
    memcpy(addr, &tmp, c);
    *len = (unsigned)inLen;
}

int Fail() {
    SetErrno(LinuxErrnoFromWsa(WSAGetLastError()));
    return -1;
}

bool MapSockOpt(int &level, int &name) {
#ifdef __linux__
    // Android uses the same kernel socket options on x86-64 Linux.
    if (level == IPPROTO_TCP || (level == SOL_SOCKET && name == SO_REUSEPORT))
        return true;
#endif
    if (level == 1) {
        level = SOL_SOCKET;
        switch (name) {
        case 2: name = SO_REUSEADDR; return true;
        case 4: name = SO_ERROR; return true;
        case 6: name = SO_BROADCAST; return true;
        case 7: name = SO_SNDBUF; return true;
        case 8: name = SO_RCVBUF; return true;
        case 9: name = SO_KEEPALIVE; return true;
        case 13: name = SO_LINGER; return true;
        case 15: name = SO_REUSEADDR; return true;
        case 20: name = SO_RCVTIMEO; return true;
        case 21: name = SO_SNDTIMEO; return true;
        default: return false;
        }
    }
    if (level == 6)
        return name == 1;
    if (level == 0) {
        switch (name) {
        case 1: name = IP_TOS; return true;
        case 2: name = IP_TTL; return true;
#if defined(_WIN32) || defined(__linux__)
        case 10: name = IP_MTU_DISCOVER; return true;
#endif
        default: return false;
        }
    }
    if (level == 41) {
        switch (name) {
        case 26: name = IPV6_V6ONLY; return true;
        case 16: name = IPV6_UNICAST_HOPS; return true;
        default: return false;
        }
    }
    return false;
}

std::vector<std::string> EmulatorSuffixes() {
    std::vector<std::string> out;
    if (const char *env = getenv("NW_EMU_HOST_SUFFIXES")) {
        std::string s = env;
        size_t pos = 0;
        while (pos <= s.size()) {
            size_t comma = s.find(',', pos);
            std::string item = s.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
            if (!item.empty())
                out.push_back(item);
            if (comma == std::string::npos)
                break;
            pos = comma + 1;
        }
    }
    return out;
}

bool RedirectedHost(const char *host) {
    if (!host)
        return false;
    static const std::vector<std::string> suffixes = EmulatorSuffixes();
    std::string h = host;
    for (const std::string &s : suffixes)
        if (h.size() >= s.size() && _stricmp(h.c_str() + h.size() - s.size(), s.c_str()) == 0)
            return true;
    return false;
}

void RedirectDestination(sockaddr_storage &a) {
    if (a.ss_family != AF_INET)
        return;
    auto &in = (sockaddr_in &)a;
    if (in.sin_addr.s_addr != htonl(INADDR_LOOPBACK))
        return;
    const char *env = nullptr;
    if (ntohs(in.sin_port) == 80)
        env = getenv("NW_EMU_HTTP_PORT");
    else if (ntohs(in.sin_port) == 443)
        env = getenv("NW_EMU_HTTPS_PORT");
    if (env)
        in.sin_port = htons((u_short)atoi(env));
}

int NewSocketFd(SOCKET s, int family, bool nonblock) {
    VirtualFile vf;
    vf.sock = (uint64_t)s;
    vf.family = family;
    vf.nonblock = nonblock;
    if (nonblock) {
        u_long mode = 1;
        ioctlsocket(s, FIONBIO, &mode);
    }
    return AddVirtual(vf);
}

SOCKET Sock(int fd) {
    uint64_t s = SocketOf(fd);
    if (s == kNoSocket)
        SetErrno(88);
    return (SOCKET)s;
}

struct BionicAddrinfo {
    int ai_flags, ai_family, ai_socktype, ai_protocol;
    uint32_t ai_addrlen;
    char *ai_canonname;
    void *ai_addr;
    BionicAddrinfo *ai_next;
};

struct BionicMsghdr {
    void *msg_name;
    uint32_t msg_namelen;
    struct Iov {
        void *base;
        size_t len;
    } *msg_iov;
    size_t msg_iovlen;
    void *msg_control;
    size_t msg_controllen;
    int msg_flags;
};

struct BionicMmsghdr {
    BionicMsghdr hdr;
    unsigned len;
};

struct BionicHostent {
    char *h_name;
    char **h_aliases;
    int h_addrtype;
    int h_length;
    char **h_addr_list;
};

int HostMsgFlags(int f) {
#ifdef _WIN32
    return f & (MSG_PEEK | MSG_OOB);
#else
    int out = f & (MSG_PEEK | MSG_OOB);
    if (f & 0x40) out |= MSG_DONTWAIT;
#ifdef MSG_NOSIGNAL
    if (f & 0x4000) out |= MSG_NOSIGNAL;
#endif
    return out;
#endif
}

}

namespace NoobWarrior::Android {

int LinuxErrnoFromWsa(int e) {
    switch (e) {
    case WSAEWOULDBLOCK: return 11;
    case WSAEINPROGRESS: return L_EINPROGRESS;
    case WSAEALREADY: return 114;
    case WSAENOTSOCK: return 88;
    case WSAEMSGSIZE: return 90;
    case WSAEAFNOSUPPORT: return 97;
    case WSAEADDRINUSE: return 98;
    case WSAEADDRNOTAVAIL: return 99;
    case WSAENETDOWN: return 100;
    case WSAENETUNREACH: return 101;
    case WSAECONNABORTED: return 103;
    case WSAECONNRESET: return 104;
    case WSAENOBUFS: return 105;
    case WSAEISCONN: return 106;
    case WSAENOTCONN: return 107;
    case WSAETIMEDOUT: return 110;
    case WSAECONNREFUSED: return 111;
    case WSAEHOSTUNREACH: return 113;
    case WSAEACCES: return 13;
    case WSAEINVAL: return 22;
    case WSAEFAULT: return 14;
    case WSAEINTR: return 4;
#ifndef _WIN32
    case EPIPE: return 32;
    case EBADF: return 9;
#endif
    default: return 5;
    }
}

}

BIONIC_FN(int, socket, int domain, int type, int protocol) {
    SOCKET s = domain == L_AF_NETLINK ? NetlinkSocket() : socket(ToHostFamily(domain), type & L_SOCK_TYPE_MASK, protocol);
    if (s == INVALID_SOCKET)
        return Fail();
    return NewSocketFd(s, domain, (type & L_SOCK_NONBLOCK) != 0);
}

BIONIC_FN(int, socketpair, int, int type, int, int *out) {
    SOCKET listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    SockLen len = sizeof(a);
    bind(listener, (sockaddr *)&a, sizeof(a));
    listen(listener, 1);
    getsockname(listener, (sockaddr *)&a, &len);
    SOCKET c = socket(AF_INET, SOCK_STREAM, 0);
    connect(c, (sockaddr *)&a, sizeof(a));
    SOCKET s = accept(listener, nullptr, nullptr);
    closesocket(listener);
    if (c == INVALID_SOCKET || s == INVALID_SOCKET)
        return Fail();
    bool nb = (type & L_SOCK_NONBLOCK) != 0;
    out[0] = NewSocketFd(c, 1, nb);
    out[1] = NewSocketFd(s, 1, nb);
    return 0;
}

BIONIC_FN(int, connect, int fd, const void *addr, unsigned len) {
    SOCKET s = Sock(fd);
    if (s == INVALID_SOCKET) return -1;
    sockaddr_storage a;
    int l = ToHostAddr(addr, len, a);
    RedirectDestination(a);
    if (connect(s, (sockaddr *)&a, l) == 0)
        return 0;
    int e = WSAGetLastError();
    SetErrno(e == WSAEWOULDBLOCK ? L_EINPROGRESS : LinuxErrnoFromWsa(e));
    return -1;
}

BIONIC_FN(int, bind, int fd, const void *addr, unsigned len) {
    if (IsNetlink(fd))
        return 0;
    SOCKET s = Sock(fd);
    if (s == INVALID_SOCKET) return -1;
    sockaddr_storage a;
    int l = ToHostAddr(addr, len, a);
    return bind(s, (sockaddr *)&a, l) == 0 ? 0 : Fail();
}

BIONIC_FN(int, listen, int fd, int backlog) {
    SOCKET s = Sock(fd);
    if (s == INVALID_SOCKET) return -1;
    return listen(s, backlog) == 0 ? 0 : Fail();
}

BIONIC_FN(int, accept4, int fd, void *addr, unsigned *len, int flags) {
    SOCKET s = Sock(fd);
    if (s == INVALID_SOCKET) return -1;
    sockaddr_storage a;
    SockLen l = sizeof(a);
    SOCKET c = accept(s, (sockaddr *)&a, &l);
    if (c == INVALID_SOCKET)
        return Fail();
    ToLinuxAddr(a, l, addr, len);
    VirtualFile parent;
    LookupVirtual(fd, &parent);
    return NewSocketFd(c, parent.family, (flags & L_SOCK_NONBLOCK) != 0);
}
BIONIC_FN(int, accept, int fd, void *addr, unsigned *len) { return bionic_accept4(fd, addr, len, 0); }

BIONIC_FN(int, shutdown, int fd, int how) {
    SOCKET s = Sock(fd);
    if (s == INVALID_SOCKET) return -1;
    return shutdown(s, how) == 0 ? 0 : Fail();
}

BIONIC_FN(long long, sendto, int fd, const void *buf, size_t n, int flags, const void *addr, unsigned len) {
    SOCKET s = Sock(fd);
    if (s == INVALID_SOCKET) return -1;
    int r;
    if (IsNetlink(fd)) {
        uint32_t seq = n >= 12 ? ((const uint32_t *)buf)[2] : 0;
        uint16_t type = n >= 6 ? ((const uint16_t *)buf)[2] : 0;
        if (type == 22) {  // RTM_GETADDR
            std::vector<uint8_t> reply = NetlinkAddressDump(seq);
            send(s, (const char *)reply.data(), (int)reply.size(), 0);
            Log("[netlink] listed %zu addresses", (reply.size() - 20) / 40);
        } else
            Log("[netlink] request type %u unsupported", type);
        return (long long)n;
    }
    if (addr) {
        sockaddr_storage a;
        int l = ToHostAddr(addr, len, a);
        RedirectDestination(a);
        r = sendto(s, (const char *)buf, (int)n, HostMsgFlags(flags), (sockaddr *)&a, l);
    } else
        r = send(s, (const char *)buf, (int)n, HostMsgFlags(flags));
    return r < 0 ? Fail() : r;
}
BIONIC_FN(long long, __sendto_chk, int fd, const void *buf, size_t n, size_t, int flags, const void *addr, unsigned len) {
    return bionic_sendto(fd, buf, n, flags, addr, len);
}

BIONIC_FN(long long, recvfrom, int fd, void *buf, size_t n, int flags, void *addr, unsigned *len) {
    SOCKET s = Sock(fd);
    if (s == INVALID_SOCKET) return -1;
    sockaddr_storage a;
    SockLen l = sizeof(a);
    int r = recvfrom(s, (char *)buf, (int)n, HostMsgFlags(flags), addr ? (sockaddr *)&a : nullptr, addr ? &l : nullptr);
    if (r < 0)
        return Fail();
    if (addr)
        ToLinuxAddr(a, l, addr, len);
    return r;
}

BIONIC_FN(long long, sendmsg, int fd, const BionicMsghdr *m, int flags) {
    std::vector<uint8_t> data;
    for (size_t i = 0; i < m->msg_iovlen; i++)
        data.insert(data.end(), (uint8_t *)m->msg_iov[i].base, (uint8_t *)m->msg_iov[i].base + m->msg_iov[i].len);
    return bionic_sendto(fd, data.data(), data.size(), flags, m->msg_name, m->msg_namelen);
}

BIONIC_FN(long long, recvmsg, int fd, BionicMsghdr *m, int flags) {
    size_t total = 0;
    for (size_t i = 0; i < m->msg_iovlen; i++)
        total += m->msg_iov[i].len;
    std::vector<uint8_t> data(total);
    long long r = bionic_recvfrom(fd, data.data(), total, flags, m->msg_name, &m->msg_namelen);
    if (r < 0)
        return r;
    size_t off = 0;
    for (size_t i = 0; i < m->msg_iovlen && off < (size_t)r; i++) {
        size_t c = std::min(m->msg_iov[i].len, (size_t)r - off);
        memcpy(m->msg_iov[i].base, data.data() + off, c);
        off += c;
    }
    m->msg_controllen = 0;
    m->msg_flags = 0;
    return r;
}

BIONIC_FN(int, sendmmsg, int fd, BionicMmsghdr *v, unsigned n, int flags) {
    unsigned i = 0;
    for (; i < n; i++) {
        long long r = bionic_sendmsg(fd, &v[i].hdr, flags);
        if (r < 0)
            return i ? (int)i : -1;
        v[i].len = (unsigned)r;
    }
    return (int)i;
}

BIONIC_FN(int, recvmmsg, int fd, BionicMmsghdr *v, unsigned n, int flags, void *) {
    unsigned i = 0;
    for (; i < n; i++) {
        long long r = bionic_recvmsg(fd, &v[i].hdr, i ? flags | 0x40 : flags);
        if (r < 0)
            return i ? (int)i : -1;
        v[i].len = (unsigned)r;
        if (FdReadiness(fd, kPollIn) == 0)
            return (int)i + 1;
    }
    return (int)i;
}

BIONIC_FN(void *, __cmsg_nxthdr, void *, void *) { return nullptr; }

BIONIC_FN(int, getsockopt, int fd, int level, int name, void *val, unsigned *len) {
    SOCKET s = Sock(fd);
    if (s == INVALID_SOCKET) return -1;
    int lin = level, nm = name;
    if (!MapSockOpt(level, name)) {
        Log("[getsockopt] level %d name %d unsupported", lin, nm);
        if (val && len && *len >= 4)
            *(int *)val = 0;
        return 0;
    }
    SockLen l = (SockLen)*len;
    if (getsockopt(s, level, name, (char *)val, &l) != 0)
        return Fail();
    if (lin == 1 && nm == 4 && l >= 4)
        *(int *)val = *(int *)val ? LinuxErrnoFromWsa(*(int *)val) : 0;
    *len = (unsigned)l;
    return 0;
}

BIONIC_FN(int, setsockopt, int fd, int level, int name, const void *val, unsigned len) {
    SOCKET s = Sock(fd);
    if (s == INVALID_SOCKET) return -1;
    int lin = level, nm = name;
    if (!MapSockOpt(level, name)) {
        // WebRTC enables SO_TIMESTAMP (SOL_SOCKET/29) on every ICE UDP socket; recvmsg clears
        // control data, so ignore it quietly instead of flooding the log on every probe.
        if (!(lin == 1 && nm == 29))
            Log("[setsockopt] level %d name %d ignored", lin, nm);
        return 0;
    }
    if (setsockopt(s, level, name, (const char *)val, (int)len) != 0) {
        Log("[setsockopt] level %d name %d failed (%d)", lin, nm, WSAGetLastError());
        return 0;
    }
    return 0;
}

BIONIC_FN(int, getsockname, int fd, void *addr, unsigned *len) {
    SOCKET s = Sock(fd);
    if (s == INVALID_SOCKET) return -1;
    sockaddr_storage a;
    SockLen l = sizeof(a);
    if (getsockname(s, (sockaddr *)&a, &l) != 0)
        return Fail();
    ToLinuxAddr(a, l, addr, len);
    return 0;
}

BIONIC_FN(int, getpeername, int fd, void *addr, unsigned *len) {
    SOCKET s = Sock(fd);
    if (s == INVALID_SOCKET) return -1;
    sockaddr_storage a;
    SockLen l = sizeof(a);
    if (getpeername(s, (sockaddr *)&a, &l) != 0)
        return Fail();
    ToLinuxAddr(a, l, addr, len);
    return 0;
}

BIONIC_FN(int, ioctl_impl, int fd, unsigned long long req, ElfVaList *ap) {
    SOCKET s = (SOCKET)SocketOf(fd);
    if (req == 0x541b && s != INVALID_SOCKET) {
        u_long avail = 0;
        ioctlsocket(s, FIONREAD, &avail);
        *(int *)ap->NextGp() = (int)avail;
        return 0;
    }
    if (req == 0x5421) {
        SetVirtualNonblock(fd, *(int *)ap->NextGp() != 0);
        return 0;
    }
    if (req == 0x8912) {  // SIOCGIFCONF
        char *conf = (char *)ap->NextGp();
        int &len = *(int *)conf;
        char *buf = *(char **)(conf + 8);
        std::vector<NetInterface> list = ListInterfaces();
        int used = 0;
        for (const NetInterface &i : list) {
            if (buf && used + 40 > len)
                break;
            if (buf) {
                char *ifr = buf + used;
                memset(ifr, 0, 40);
                strncpy(ifr, i.name.c_str(), 15);
                *(uint16_t *)(ifr + 16) = AF_INET;
                memcpy(ifr + 20, &i.address, 4);
            }
            used += 40;
        }
        len = used;
        return 0;
    }
    if (req == 0x8913 || req == 0x8915 || req == 0x891b) {  // SIOCGIFFLAGS, SIOCGIFADDR, SIOCGIFNETMASK
        char *ifr = (char *)ap->NextGp();
        for (const NetInterface &i : ListInterfaces())
            if (i.name == ifr) {
                if (req == 0x8913) {
                    *(short *)(ifr + 16) = i.flags;
                } else {
                    memset(ifr + 16, 0, 16);
                    *(uint16_t *)(ifr + 16) = AF_INET;
                    uint32_t mask = i.prefix ? htonl(~0u << (32 - i.prefix)) : 0;
                    memcpy(ifr + 20, req == 0x8915 ? (const void *)&i.address : &mask, 4);
                }
                return 0;
            }
        SetErrno(19);
        return -1;
    }
    Log("[ioctl] fd %d req 0x%llx unsupported", fd, req);
    SetErrno(25);
    return -1;
}

BIONIC_FN(int, getaddrinfo, const char *node, const char *service, const BionicAddrinfo *hints, BionicAddrinfo **res) {
    addrinfo h{};
    if (hints) {
        h.ai_flags = hints->ai_flags & (AI_PASSIVE | AI_CANONNAME | AI_NUMERICHOST);
        if (hints->ai_flags & 0x1000) h.ai_flags |= AI_NUMERICSERV;
        if (hints->ai_flags & 0x400) h.ai_flags |= AI_ADDRCONFIG;
        h.ai_family = ToHostFamily(hints->ai_family);
        h.ai_socktype = hints->ai_socktype & L_SOCK_TYPE_MASK;
        h.ai_protocol = hints->ai_protocol;
    }
    const char *lookup = RedirectedHost(node) ? "127.0.0.1" : node;
    if (lookup != node)
        Log("[dns] %s -> emulator", node);
    addrinfo *list = nullptr;
    int r = getaddrinfo(lookup, service, hints ? &h : nullptr, &list);
    if (r != 0) {
        Log("[dns] %s failed (%d)", node ? node : "(null)", r);
        *res = nullptr;
        return r == EAI_NONAME ? 8 : r == EAI_AGAIN ? 2 : r == EAI_FAIL ? 4 : 8;
    }
    BionicAddrinfo *head = nullptr, **tail = &head;
    for (addrinfo *a = list; a; a = a->ai_next) {
        auto *b = (BionicAddrinfo *)bionic_malloc(sizeof(BionicAddrinfo) + sizeof(sockaddr_storage));
        memset(b, 0, sizeof(*b));
        b->ai_flags = hints ? hints->ai_flags : 0;
        b->ai_family = ToLinuxFamily(a->ai_family);
        b->ai_socktype = a->ai_socktype;
        b->ai_protocol = a->ai_protocol;
        b->ai_addr = b + 1;
        sockaddr_storage tmp{};
        memcpy(&tmp, a->ai_addr, a->ai_addrlen);
        unsigned len = sizeof(sockaddr_storage);
        ToLinuxAddr(tmp, (int)a->ai_addrlen, b->ai_addr, &len);
        b->ai_addrlen = (uint32_t)a->ai_addrlen;
        if (a->ai_canonname) {
            size_t n = strlen(a->ai_canonname) + 1;
            b->ai_canonname = (char *)bionic_malloc(n);
            memcpy(b->ai_canonname, a->ai_canonname, n);
        }
        *tail = b;
        tail = &b->ai_next;
    }
    freeaddrinfo(list);
    *res = head;
    return 0;
}

BIONIC_FN(void, freeaddrinfo, BionicAddrinfo *a) {
    while (a) {
        BionicAddrinfo *next = a->ai_next;
        bionic_free(a->ai_canonname);
        bionic_free(a);
        a = next;
    }
}

BIONIC_FN(const char *, gai_strerror, int e) {
    static thread_local char buf[48];
    snprintf(buf, sizeof(buf), "getaddrinfo error %d", e);
    return buf;
}

BIONIC_FN(int, getnameinfo, const void *addr, unsigned len, char *host, unsigned hostlen, char *serv, unsigned servlen,
          int flags) {
    sockaddr_storage a;
    int l = ToHostAddr(addr, len, a);
    return getnameinfo((sockaddr *)&a, l, host, hostlen, serv, servlen, flags & (NI_NUMERICHOST | NI_NUMERICSERV));
}

BIONIC_FN(BionicHostent *, gethostbyname, const char *name) {
    static thread_local BionicHostent he;
    static thread_local char nameBuf[256];
    static thread_local uint8_t addrs[8][4];
    static thread_local char *list[9];
    static thread_local char *aliases[1];
    addrinfo h{}, *res = nullptr;
    h.ai_family = AF_INET;
    if (getaddrinfo(RedirectedHost(name) ? "127.0.0.1" : name, nullptr, &h, &res) != 0)
        return nullptr;
    int n = 0;
    for (addrinfo *a = res; a && n < 8; a = a->ai_next, n++) {
        memcpy(addrs[n], &((sockaddr_in *)a->ai_addr)->sin_addr, 4);
        list[n] = (char *)addrs[n];
    }
    list[n] = nullptr;
    freeaddrinfo(res);
    strncpy(nameBuf, name, sizeof(nameBuf) - 1);
    aliases[0] = nullptr;
    he = {nameBuf, aliases, 2, 4, list};
    return &he;
}

BIONIC_FN(int, inet_pton, int family, const char *src, void *dst) { return inet_pton(ToHostFamily(family), src, dst); }
BIONIC_FN(const char *, inet_ntop, int family, const void *src, char *dst, unsigned size) {
    return inet_ntop(ToHostFamily(family), src, dst, size);
}
BIONIC_FN(int, gethostname, char *name, size_t len) {
    strncpy(name, "localhost", len);
    return 0;
}
BIONIC_FN(unsigned, if_nametoindex, const char *name) {
    for (const NetInterface &i : ListInterfaces())
        if (name && i.name == name)
            return i.index;
    return 1;
}
BIONIC_FN(char *, if_indextoname, unsigned index, char *buf) {
    for (const NetInterface &i : ListInterfaces())
        if (i.index == index) {
            strncpy(buf, i.name.c_str(), 15);
            buf[15] = 0;
            return buf;
        }
    strcpy(buf, "wlan0");
    return buf;
}
