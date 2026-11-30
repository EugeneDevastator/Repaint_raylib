/* Platform includes ONLY here, never in the header */
#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #define NOMINMAX
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #pragma comment(lib, "ws2_32.lib")
#else
  #include <sys/socket.h>
  #include <netinet/in.h>
  #include <arpa/inet.h>
  #include <unistd.h>
  #include <errno.h>
  #include <sys/select.h>
  #include <netdb.h>
#endif

#include "sock_platform.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>

/* ── helpers to convert opaque handle ──────────────────────────────────── */

#define SOCK_BACKLOG 16

#ifdef _WIN32
  static SOCKET to_native(sock_t s) { return (SOCKET)s; }
  static sock_t from_native(SOCKET s) { return (sock_t)s; }
#else
  static int    to_native(sock_t s)  { return (int)s; }
  static sock_t from_native(int s)   { return (sock_t)s; }
#endif

/* Wait (bounded) until the socket is writable/readable. Needed because a
 * blocking socket can still report EWOULDBLOCK/WSAEWOULDBLOCK on some
 * platforms; dropping the rest of a packet would desync the stream. */
static int sock_wait(sock_t s, int forWrite) {
#ifdef _WIN32
    SOCKET ns = to_native(s);
    fd_set set;
    FD_ZERO(&set);
    FD_SET(ns, &set);
    struct timeval tv;
    tv.tv_sec  = 5;
    tv.tv_usec = 0;
    int rc = forWrite ? select(0, NULL, &set, NULL, &tv)
                      : select(0, &set,  NULL, NULL, &tv);
    return rc > 0;
#else
    int ns = to_native(s);
    fd_set set;
    FD_ZERO(&set);
    FD_SET(ns, &set);
    struct timeval tv;
    tv.tv_sec  = 5;
    tv.tv_usec = 0;
    int rc = forWrite ? select(ns + 1, NULL, &set, NULL, &tv)
                      : select(ns + 1, &set,  NULL, NULL, &tv);
    return rc > 0;
#endif
}

/* ── Windows ────────────────────────────────────────────────────────────── */

#ifdef _WIN32

static char s_errbuf[128];

static void sock_set_error(const char* what, int code) {
    snprintf(s_errbuf, sizeof(s_errbuf), "%s (%d)", what, code);
}

const char* sock_last_error(void) {
    if (s_errbuf[0]) return s_errbuf;
    snprintf(s_errbuf, sizeof(s_errbuf), "WSA error %d", WSAGetLastError());
    return s_errbuf;
}

int sock_init(void) {
    WSADATA wd;
    return WSAStartup(MAKEWORD(2,2), &wd) == 0 ? 1 : 0;
}

void sock_shutdown(void) { WSACleanup(); }

void sock_close(sock_t s) {
    if (s != SOCK_INVALID) closesocket(to_native(s));
}

void sock_disconnect(sock_t s) {
    if (s != SOCK_INVALID) {
        shutdown(to_native(s), SD_BOTH);
        closesocket(to_native(s));
    }
}

int sock_send_all(sock_t s, const uint8_t* buf, size_t len) {
    SOCKET ns = to_native(s);
    while (len > 0) {
        int chunk = (len > (size_t)INT_MAX) ? INT_MAX : (int)len;
        int n = send(ns, (const char*)buf, chunk, 0);
        if (n == SOCKET_ERROR) {
            int e = WSAGetLastError();
            if (e == WSAEINTR) continue;
            if (e == WSAEWOULDBLOCK || e == WSAENOBUFS) {
                if (sock_wait(s, 1)) continue;
                return 0;
            }
            return 0;
        }
        if (n == 0) return 0;
        buf += n;
        len -= (size_t)n;
    }
    return 1;
}

int sock_recv_all(sock_t s, uint8_t* buf, size_t len) {
    SOCKET ns = to_native(s);
    while (len > 0) {
        int chunk = (len > (size_t)INT_MAX) ? INT_MAX : (int)len;
        int n = recv(ns, (char*)buf, chunk, 0);
        if (n == 0) return 0;
        if (n == SOCKET_ERROR) {
            int e = WSAGetLastError();
            if (e == WSAEINTR) continue;
            if (e == WSAEWOULDBLOCK) {
                if (sock_wait(s, 0)) continue;
            }
            return 0;
        }
        buf += n;
        len -= (size_t)n;
    }
    return 1;
}

sock_t sock_connect(const char* addr, int port) {
    s_errbuf[0] = '\0';
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    char portStr[16];
    snprintf(portStr, sizeof(portStr), "%d", port);

    struct addrinfo* res = NULL;
    int gai = getaddrinfo(addr, portStr, &hints, &res);
    if (gai != 0 || !res) {
        sock_set_error("getaddrinfo", gai);
        return SOCK_INVALID;
    }

    SOCKET s = INVALID_SOCKET;
    int lastErr = 0;
    for (struct addrinfo* ai = res; ai; ai = ai->ai_next) {
        s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s == INVALID_SOCKET) { lastErr = WSAGetLastError(); continue; }
        if (getenv("REPAINT_NET_DEBUG")) {
            struct sockaddr_in* sin = (struct sockaddr_in*)ai->ai_addr;
            fprintf(stderr, "[sock] trying %s:%d family=%d type=%d\n",
                    inet_ntoa(sin->sin_addr), (int)ntohs(sin->sin_port),
                    ai->ai_family, ai->ai_socktype);
        }
        if (connect(s, ai->ai_addr, (int)ai->ai_addrlen) == 0) break;
        lastErr = WSAGetLastError();
        if (getenv("REPAINT_NET_DEBUG"))
            fprintf(stderr, "[sock] connect failed: %d\n", lastErr);
        closesocket(s);
        s = INVALID_SOCKET;
    }
    freeaddrinfo(res);
    if (s == INVALID_SOCKET) {
        sock_set_error("connect", lastErr);
        return SOCK_INVALID;
    }
    return from_native(s);
}

sock_t sock_listen(int port) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) return SOCK_INVALID;

    int opt = 1;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port        = htons((uint16_t)port);

    if (bind(s, (struct sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        closesocket(s); return SOCK_INVALID;
    }
    if (listen(s, SOCK_BACKLOG) == SOCKET_ERROR) {
        closesocket(s); return SOCK_INVALID;
    }
    return from_native(s);
}

sock_t sock_accept(sock_t listener) {
    struct sockaddr_in cli;
    int cli_len = sizeof(cli);
    SOCKET s = accept(to_native(listener), (struct sockaddr*)&cli, &cli_len);
    if (s == INVALID_SOCKET) return SOCK_INVALID;
    return from_native(s);
}

/* ── POSIX ──────────────────────────────────────────────────────────────── */

#else

const char* sock_last_error(void) { return strerror(errno); }
int  sock_init(void)     { return 1; }
void sock_shutdown(void) {}

void sock_close(sock_t s) {
    if (s != SOCK_INVALID) close(to_native(s));
}

void sock_disconnect(sock_t s) {
    if (s != SOCK_INVALID) {
        shutdown(to_native(s), SHUT_RDWR);
        close(to_native(s));
    }
}

int sock_send_all(sock_t s, const uint8_t* buf, size_t len) {
    int ns = to_native(s);
    while (len > 0) {
        ssize_t n = send(ns, buf, len, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOBUFS) {
                if (sock_wait(s, 1)) continue;
                return 0;
            }
            return 0;
        }
        if (n == 0) return 0;
        buf += n;
        len -= (size_t)n;
    }
    return 1;
}

int sock_recv_all(sock_t s, uint8_t* buf, size_t len) {
    int ns = to_native(s);
    while (len > 0) {
        ssize_t n = recv(ns, buf, len, 0);
        if (n == 0) return 0;
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                if (sock_wait(s, 0)) continue;
            }
            return 0;
        }
        buf += n;
        len -= (size_t)n;
    }
    return 1;
}

sock_t sock_connect(const char* addr, int port) {
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    char portStr[16];
    snprintf(portStr, sizeof(portStr), "%d", port);

    struct addrinfo* res = NULL;
    if (getaddrinfo(addr, portStr, &hints, &res) != 0 || !res)
        return SOCK_INVALID;

    int s = -1;
    for (struct addrinfo* ai = res; ai; ai = ai->ai_next) {
        s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s < 0) continue;
        if (connect(s, ai->ai_addr, ai->ai_addrlen) == 0) break;
        close(s);
        s = -1;
    }
    freeaddrinfo(res);
    if (s < 0) return SOCK_INVALID;
    return from_native(s);
}

sock_t sock_listen(int port) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return SOCK_INVALID;

    int opt = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port        = htons((uint16_t)port);

    if (bind(s, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        close(s); return SOCK_INVALID;
    }
    if (listen(s, SOCK_BACKLOG) < 0) {
        close(s); return SOCK_INVALID;
    }
    return from_native(s);
}

sock_t sock_accept(sock_t listener) {
    struct sockaddr_in cli;
    socklen_t cli_len = sizeof(cli);
    int s = accept(to_native(listener), (struct sockaddr*)&cli, &cli_len);
    if (s < 0) return SOCK_INVALID;
    return from_native(s);
}

#endif
