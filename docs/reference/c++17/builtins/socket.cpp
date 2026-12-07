#include "builtins/registry.hpp"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#endif
#ifdef _WIN32
using Socket = SOCKET;
using SockLen = int;
static constexpr Socket invalid_socket = INVALID_SOCKET;
static void close_socket(Socket s) {
    closesocket(s);
}
#else
#include <sys/socket.h>
#include <sys/select.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <unistd.h>
using Socket = int;
using SockLen = socklen_t;
static constexpr Socket invalid_socket = -1;
static void close_socket(Socket s) {
    ::close(s);
}
#endif

namespace y1 {
struct SocketState {
    Socket socket = invalid_socket;
    bool closed = false;
    int family = AF_INET, kind = SOCK_STREAM;
    ~SocketState() {
        if (!closed && socket != invalid_socket)
            close_socket(socket);
    }
};
static void start_sockets(const Loc &p) {
#ifdef _WIN32
    static bool started = []() {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    if (!started)
        fail(p, "socket initialization failed");
#else
    (void)p;
#endif
}
static std::shared_ptr<SocketState> require_socket(BuiltinContext &ctx, const Value &v) {
    auto h = ctx.handle<SocketState>(v, "socket");
    if (h->closed)
        fail(ctx.location(), "socket is closed");
    return h;
}
static Value wrap_socket(BuiltinContext &ctx, Socket s, int family, int kind) {
    if (s == invalid_socket)
        return ctx.defaults(ctx.type("class"));
    auto h = std::make_shared<SocketState>();
    h->socket = s;
    h->family = family;
    h->kind = kind;
    return ctx.manage("socket", h, h.get(), [h]() {
        if (!h->closed) {
            h->closed = true;
            close_socket(h->socket);
        }
    });
}
static BuiltinResults impl_socket(BuiltinContext &ctx) {
    start_sockets(ctx.location());
    std::string family = ctx.text(0), kind = ctx.text(1);
    int af = family == "ipv4" ? AF_INET : family == "ipv6" ? AF_INET6 : 0;
    int type = kind == "tcp" ? SOCK_STREAM : kind == "udp" ? SOCK_DGRAM : 0;
    if (!af || !type)
        fail(ctx.location(), "socket expects ipv4/ipv6 and tcp/udp");
    return {wrap_socket(ctx, ::socket(af, type, 0), af, type)};
}

static BuiltinResults impl_socketpair(BuiltinContext &ctx) {
    start_sockets(ctx.location());
    Socket server = ::socket(AF_INET, SOCK_STREAM, 0);
    if (server == invalid_socket)
        fail(ctx.location(), "socketpair allocation failed");
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    Socket first = invalid_socket, second = invalid_socket;
    bool good = false;
    do {
        if (::bind(server, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) ||
            ::listen(server, 1))
            break;
        SockLen len = sizeof(addr);
        if (::getsockname(server, reinterpret_cast<sockaddr *>(&addr), &len))
            break;
        first = ::socket(AF_INET, SOCK_STREAM, 0);
        if (first == invalid_socket ||
            ::connect(first, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)))
            break;
        second = ::accept(server, nullptr, nullptr);
        if (second == invalid_socket)
            break;
        good = true;
    } while (false);
    close_socket(server);
    if (!good) {
        if (first != invalid_socket)
            close_socket(first);
        if (second != invalid_socket)
            close_socket(second);
        fail(ctx.location(), "socketpair creation failed");
    }
    return {wrap_socket(ctx, first, AF_INET, SOCK_STREAM),
            wrap_socket(ctx, second, AF_INET, SOCK_STREAM)};
}

static BuiltinResults impl_close(BuiltinContext &ctx) {
    start_sockets(ctx.location());
    if (!ctx.args()[0].object)
        return {ctx.boolean(false)};
    auto h = ctx.handle<SocketState>(ctx.args()[0], "socket");
    if (h->closed)
        return {ctx.boolean(false)};
    h->closed = true;
    close_socket(h->socket);
    return {ctx.boolean(true)};
}

static BuiltinResults impl_select(BuiltinContext &ctx) {
    start_sockets(ctx.location());
    if (ctx.args()[0].aggregate->items.size() > FD_SETSIZE ||
        ctx.args()[1].aggregate->items.size() > FD_SETSIZE)
        fail(ctx.location(), "select set too large");
    auto valid_fd = [&](Socket value) {
#ifndef _WIN32
        if (value < 0 || value >= FD_SETSIZE)
            fail(ctx.location(), "socket exceeds select descriptor range");
#else
        (void)value;
#endif
    };
    fd_set reads, writes;
    FD_ZERO(&reads);
    FD_ZERO(&writes);
    Socket highest = 0;
    for (auto &c : ctx.args()[0].aggregate->items) {
        Socket s = require_socket(ctx, c->value)->socket;
        valid_fd(s);
        FD_SET(s, &reads);
        highest = std::max(highest, s);
    }
    for (auto &c : ctx.args()[1].aggregate->items) {
        Socket s = require_socket(ctx, c->value)->socket;
        valid_fd(s);
        FD_SET(s, &writes);
        highest = std::max(highest, s);
    }
    if (ctx.args()[0].aggregate->items.size() > FD_SETSIZE ||
        ctx.args()[1].aggregate->items.size() > FD_SETSIZE)
        fail(ctx.location(), "select set too large");
    int64_t ms = ctx.integer_arg(2);
    timeval timeout{long(ms / 1000), long((ms % 1000) * 1000)};
    int result = ::select(int(highest + 1), &reads, &writes, nullptr, ms < 0 ? nullptr : &timeout);
    if (result < 0)
        fail(ctx.location(), "select failed");
    std::vector<Value> out;
    for (size_t k = 0; k < 2; ++k) {
        Value v = ctx.defaults(ctx.array(ctx.type("class"), {-2}));
        for (auto &c : ctx.args()[k].aggregate->items) {
            Socket s = require_socket(ctx, c->value)->socket;
            if (FD_ISSET(s, k == 0 ? &reads : &writes))
                v.aggregate->items.push_back(std::make_shared<Slot>(Slot{c->value}));
        }
        v.aggregate->shape = {int64_t(v.aggregate->items.size())};
        out.push_back(v);
    }
    return out;
}

enum class Operation_socket_bind { bind, connect };
template <Operation_socket_bind operation> static BuiltinResults impl_bind(BuiltinContext &ctx) {
    start_sockets(ctx.location());
    auto h = require_socket(ctx, ctx.args()[0]);
    std::string host = ctx.text(1), port = std::to_string(ctx.integer_arg(2));
    if (ctx.integer_arg(2) < 0 || ctx.integer_arg(2) > 65535)
        fail(ctx.location(), "port out of range");
    addrinfo hints{};
    hints.ai_family = h->family;
    hints.ai_socktype = h->kind;
    if (operation == Operation_socket_bind::bind)
        hints.ai_flags = AI_PASSIVE;
    addrinfo *list = nullptr;
    int status = getaddrinfo(host.empty() ? nullptr : host.c_str(), port.c_str(), &hints, &list);
    if (status || !list)
        return {ctx.boolean(false)};
    int rc = operation == Operation_socket_bind::bind
                 ? ::bind(h->socket, list->ai_addr, SockLen(list->ai_addrlen))
                 : ::connect(h->socket, list->ai_addr, SockLen(list->ai_addrlen));
    freeaddrinfo(list);
    return {ctx.boolean(rc == 0)};
}

static BuiltinResults impl_listen(BuiltinContext &ctx) {
    start_sockets(ctx.location());
    auto h = require_socket(ctx, ctx.args()[0]);
    return {ctx.boolean(::listen(h->socket, int(ctx.integer_arg(1))) == 0)};
}

static BuiltinResults impl_accept(BuiltinContext &ctx) {
    start_sockets(ctx.location());
    auto h = require_socket(ctx, ctx.args()[0]);
    return {wrap_socket(ctx, ::accept(h->socket, nullptr, nullptr), h->family, h->kind)};
}

static BuiltinResults impl_shutdown(BuiltinContext &ctx) {
    start_sockets(ctx.location());
    auto h = require_socket(ctx, ctx.args()[0]);
    if (ctx.integer_arg(1) < 0 || ctx.integer_arg(1) > 2)
        fail(ctx.location(), "shutdown direction must be 0,1,2");
    return {ctx.boolean(::shutdown(h->socket, int(ctx.integer_arg(1))) == 0)};
}

static BuiltinResults impl_send(BuiltinContext &ctx) {
    start_sockets(ctx.location());
    auto h = require_socket(ctx, ctx.args()[0]);
    std::string data;
    for (auto &c : ctx.args()[1].aggregate->items)
        data += char(c->value.integer.low());
    int flags = ctx.args().size() > 2 ? int(ctx.integer_arg(2)) : 0;
    int result = int(::send(h->socket, data.data(), int(data.size()), flags));
    if (result < 0)
        fail(ctx.location(), "send failed");
    return {ctx.integer(result)};
}

static BuiltinResults impl_recv(BuiltinContext &ctx) {
    start_sockets(ctx.location());
    auto h = require_socket(ctx, ctx.args()[0]);
    int64_t count = ctx.integer_arg(1);
    if (count < 0 || count > 64 * 1024 * 1024)
        fail(ctx.location(), "invalid receive length");
    std::string data(size_t(count), '\0');
    int result = int(::recv(h->socket, data.data(), int(count),
                            ctx.args().size() > 2 ? int(ctx.integer_arg(2)) : 0));
    if (result < 0)
        fail(ctx.location(), "recv failed");
    data.resize(size_t(result));
    return {ctx.bytes(data)};
}

enum class Operation_socket_getsockname { getsockname, getpeername };
template <Operation_socket_getsockname operation>
static BuiltinResults impl_getsockname(BuiltinContext &ctx) {
    start_sockets(ctx.location());
    auto h = require_socket(ctx, ctx.args()[0]);
    sockaddr_storage addr{};
    SockLen len = sizeof(addr);
    int rc = operation == Operation_socket_getsockname::getsockname
                 ? ::getsockname(h->socket, reinterpret_cast<sockaddr *>(&addr), &len)
                 : ::getpeername(h->socket, reinterpret_cast<sockaddr *>(&addr), &len);
    if (rc)
        fail(ctx.location(), "socket address query failed");
    char host[NI_MAXHOST], port[NI_MAXSERV];
    if (getnameinfo(reinterpret_cast<sockaddr *>(&addr), len, host, sizeof(host), port,
                    sizeof(port), NI_NUMERICHOST | NI_NUMERICSERV))
        fail(ctx.location(), "socket address formatting failed");
    return {ctx.utf8_string(host), ctx.integer(std::stoi(port))};
}

enum class Operation_socket_setsockopt { setsockopt, getsockopt };
template <Operation_socket_setsockopt operation>
static BuiltinResults impl_setsockopt(BuiltinContext &ctx) {
    start_sockets(ctx.location());
    auto h = require_socket(ctx, ctx.args()[0]);
    std::string option = ctx.text(1);
    int level = SOL_SOCKET, opt = 0;
    if (option == "reuseaddr")
        opt = SO_REUSEADDR;
    else if (option == "keepalive")
        opt = SO_KEEPALIVE;
    else if (option == "broadcast")
        opt = SO_BROADCAST;
    else if (option == "recv_timeout_ms")
        opt = SO_RCVTIMEO;
    else if (option == "send_timeout_ms")
        opt = SO_SNDTIMEO;
    else if (option == "nodelay") {
        level = IPPROTO_TCP;
        opt = TCP_NODELAY;
    } else
        fail(ctx.location(), "unsupported socket option");
    int value = operation == Operation_socket_setsockopt::setsockopt ? int(ctx.integer_arg(2)) : 0;
    SockLen len = sizeof(value);
#ifndef _WIN32
    if (opt == SO_RCVTIMEO || opt == SO_SNDTIMEO) {
        timeval tv{value / 1000, (value % 1000) * 1000};
        SockLen size = sizeof(tv);
        int rc = operation == Operation_socket_setsockopt::setsockopt
                     ? ::setsockopt(h->socket, level, opt, &tv, sizeof(tv))
                     : ::getsockopt(h->socket, level, opt, &tv, &size);
        if (operation == Operation_socket_setsockopt::setsockopt)
            return {ctx.boolean(rc == 0)};
        if (rc)
            fail(ctx.location(), "getsockopt failed");
        return {ctx.integer(tv.tv_sec * 1000 + tv.tv_usec / 1000)};
    }
#endif
    int rc = operation == Operation_socket_setsockopt::setsockopt
                 ? ::setsockopt(h->socket, level, opt, reinterpret_cast<const char *>(&value),
                                sizeof(value))
                 : ::getsockopt(h->socket, level, opt, reinterpret_cast<char *>(&value), &len);
    if (operation == Operation_socket_setsockopt::setsockopt)
        return {ctx.boolean(rc == 0)};
    if (rc)
        fail(ctx.location(), "getsockopt failed");
    return {ctx.integer(value)};
}

void register_sockets(BuiltinRegistry &registry) {
    registry.add("sys/socket", "fn socket(const str family, const str kind) class;", &impl_socket,
                 Effects::MayFail | Effects::Network | Effects::Allocate);
    registry.add("sys/socket", "fn socketpair() (class, class);", &impl_socketpair,
                 Effects::MayFail | Effects::Network | Effects::Allocate);
    registry.add("sys/socket", "fn close(class handle) bool;", &impl_close,
                 Effects::MayFail | Effects::Network);
    registry.add("sys/socket", "fn bind(class handle, const str host, i32 port) bool;",
                 &impl_bind<Operation_socket_bind::bind>, Effects::MayFail | Effects::Network);
    registry.add("sys/socket", "fn connect(class handle, const str host, i32 port) bool;",
                 &impl_bind<Operation_socket_bind::connect>, Effects::MayFail | Effects::Network);
    registry.add("sys/socket", "fn listen(class handle, i32 backlog) bool;", &impl_listen,
                 Effects::MayFail | Effects::Network);
    registry.add("sys/socket", "fn accept(class handle) class;", &impl_accept,
                 Effects::MayFail | Effects::Network | Effects::Allocate);
    registry.add("sys/socket", "fn send(class handle, const u8[] bytes) i32;", &impl_send,
                 Effects::MayFail | Effects::Network);
    registry.add("sys/socket", "fn send(class handle, const u8[] bytes, i32 flags) i32;",
                 &impl_send, Effects::MayFail | Effects::Network);
    registry.add("sys/socket", "fn recv(class handle, i32 count) u8[*];", &impl_recv,
                 Effects::MayFail | Effects::Network | Effects::Allocate);
    registry.add("sys/socket", "fn recv(class handle, i32 count, i32 flags) u8[*];", &impl_recv,
                 Effects::MayFail | Effects::Network | Effects::Allocate);
    registry.add("sys/socket", "fn getpeername(class handle) (str, i32);",
                 &impl_getsockname<Operation_socket_getsockname::getpeername>,
                 Effects::MayFail | Effects::Network | Effects::Allocate);
    registry.add("sys/socket", "fn getsockname(class handle) (str, i32);",
                 &impl_getsockname<Operation_socket_getsockname::getsockname>,
                 Effects::MayFail | Effects::Network | Effects::Allocate);
    registry.add("sys/socket", "fn setsockopt(class handle, const str option, i32 value) bool;",
                 &impl_setsockopt<Operation_socket_setsockopt::setsockopt>,
                 Effects::MayFail | Effects::Network);
    registry.add("sys/socket", "fn getsockopt(class handle, const str option) i32;",
                 &impl_setsockopt<Operation_socket_setsockopt::getsockopt>,
                 Effects::MayFail | Effects::Network);
    registry.add("sys/socket", "fn shutdown(class handle, i32 direction) bool;", &impl_shutdown,
                 Effects::MayFail | Effects::Network);
    registry.add("sys/socket",
                 "fn select(const class[] readers, const class[] writers, i32 timeout_ms) "
                 "(class[*], class[*]);",
                 &impl_select, Effects::MayFail | Effects::Allocate | Effects::Network);
}
} // namespace y1
