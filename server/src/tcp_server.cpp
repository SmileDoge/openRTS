#include <openrts/server/transport.hpp>

#include <openrts/core/crash_report.hpp>
#include <openrts/net/datagram.hpp>
#include <openrts/ui/text.hpp>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <iterator>
#include <map>
#include <mutex>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace openrts::server {

// The errors in the interface language (ui/src/text_console.cpp).
using ui::tr;
using ui::trf;

namespace {

#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket no_socket = INVALID_SOCKET;
struct WinsockInit {
    bool ok = false;
    WinsockInit() {
        WSADATA data{};
        ok = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }
    ~WinsockInit() {
        if (ok) WSACleanup();
    }
};
bool network_ready() {
    static WinsockInit init;
    return init.ok;
}
void close_socket(const Socket s) { closesocket(s); }
void shut(const Socket s) { shutdown(s, SD_BOTH); }
int socket_error() { return WSAGetLastError(); }
#else
using Socket = int;
constexpr Socket no_socket = -1;
bool network_ready() { return true; }
void close_socket(const Socket s) { ::close(s); }
void shut(const Socket s) { shutdown(s, SHUT_RDWR); }
int socket_error() { return errno; }
#endif

// False at the end, `why` saying which (the journal: why a player left).
bool read_exact(const Socket s, std::uint8_t* out, std::size_t size, std::string& why) {
    while (size > 0) {
        const auto got = ::recv(s, reinterpret_cast<char*>(out), static_cast<int>(std::min<std::size_t>(size, 1 << 16)), 0);
        if (got == 0) {
            why = tr("the other side closed the connection");
            return false;
        }
        if (got < 0) {
            why = trf("receive error %d", socket_error());
            return false;
        }
        out += got;
        size -= static_cast<std::size_t>(got);
    }
    return true;
}

bool write_all(const Socket s, const std::uint8_t* data, std::size_t size, std::string& why) {
    while (size > 0) {
        const auto sent = ::send(s, reinterpret_cast<const char*>(data), static_cast<int>(std::min<std::size_t>(size, 1 << 20)), 0);
        if (sent <= 0) {
            why = trf("send error %d", socket_error());
            return false;
        }
        data += sent;
        size -= static_cast<std::size_t>(sent);
    }
    return true;
}

bool readable_within(const Socket s, const int timeout_ms) {
#ifdef _WIN32
    WSAPOLLFD fd{};
    fd.fd = s;
    fd.events = POLLRDNORM;
    return WSAPoll(&fd, 1, timeout_ms) > 0;
#else
    pollfd fd{};
    fd.fd = s;
    fd.events = POLLIN;
    return poll(&fd, 1, timeout_ms) > 0;
#endif
}

double steady_seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string address_text(const sockaddr_storage& address) {
    char host[INET6_ADDRSTRLEN]{};
    std::uint16_t port = 0;
    if (address.ss_family == AF_INET) {
        const auto& a = reinterpret_cast<const sockaddr_in&>(address);
        inet_ntop(AF_INET, &a.sin_addr, host, sizeof host);
        port = ntohs(a.sin_port);
    } else if (address.ss_family == AF_INET6) {
        const auto& a = reinterpret_cast<const sockaddr_in6&>(address);
        inet_ntop(AF_INET6, &a.sin6_addr, host, sizeof host);
        port = ntohs(a.sin6_port);
    }
    return std::string(host) + ":" + std::to_string(port);
}

// A package a newer one of the same key supersedes while still queued (a
// train's place, its fast motion, a helper's view of its cars; not a cab's,
// which carries its sound triggers):
// on a link slower than the stream (testers 2026-12-01, Radmin: the other
// player's train 100 m behind, put right minutes after it stopped) the
// newest goes, not minutes of old ones. 0: none.
std::uint64_t superseding_key(const net::Bytes& bytes) {
    if (bytes.size() < 6 + 4) return 0;
    const auto id = static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8));
    const auto u32_at = [&](const std::size_t at) {
        return static_cast<std::uint32_t>(bytes[at] | (bytes[at + 1] << 8) | (bytes[at + 2] << 16) | (static_cast<std::uint32_t>(bytes[at + 3]) << 24));
    };
    const std::uint64_t train = u32_at(6);
    switch (id) {
    case 0x4603: // train_pos
    case 0x45EE: // openrts_train_motion
    case 0x45E5: // openrts_helper_cars
        return (std::uint64_t{id} << 48) | train;
    default:
        return 0;
    }
}

// One write takes queued packages up to this size together.
constexpr std::size_t send_batch = 64u << 10;

// A queue past these sizes is told to the journal once each (a player's link
// slower than what is sent to him: his queue only grows).
constexpr std::size_t queue_marks[] = {4u << 20, 16u << 20, 64u << 20, 256u << 20};

} // namespace

struct TcpServer::Impl {
    struct Connection {
        Socket socket = no_socket;
        std::mutex mutex;
        std::condition_variable wake;
        std::deque<net::Bytes> queue;
        std::size_t queued_bytes = 0;
        std::size_t marks_told = 0; // queue_marks passed and told
        bool closing = false; // close once the queue is empty
        bool gone = false;    // the reader saw the end
        std::string why;      // why the sender ended (the reader's end then says it)
        ~Connection() {
            if (socket != no_socket) close_socket(socket);
        }
    };

    Socket listener = no_socket;
    std::uint16_t bound_port = 0;
    std::atomic<bool> running = false;
    std::thread acceptor;
    std::mutex mutex; // connections, events
    std::map<ConnectionId, std::shared_ptr<Connection>> connections;
    std::vector<NetEvent> events;
    std::atomic<int> live = 0; // connection threads still running
    ConnectionId next_id = 1;
    std::atomic<std::uint64_t> bytes_in = 0, bytes_out = 0, packages_in = 0;

    // The positions by UDP (net/datagram.hpp): one socket on the TCP
    // port's number; each offered connection's token, its player's address
    // as its hello came from and when.
    struct Peer {
        std::uint64_t token{};
        sockaddr_storage address{};
        socklen_t size = 0;
        double heard = -1.0e9;
    };
    Socket udp = no_socket;
    std::thread udp_reader;
    std::mutex udp_mutex;
    std::map<ConnectionId, Peer> peers;

    void datagram_loop() {
        core::name_this_thread("network: UDP");
        std::vector<std::uint8_t> buffer(2048);
        while (running) {
            if (!readable_within(udp, 100)) continue;
            sockaddr_storage from{};
            socklen_t size = sizeof from;
            const auto got = ::recvfrom(udp, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0,
                                        reinterpret_cast<sockaddr*>(&from), &size);
            if (got <= 0) continue;
            bytes_in += static_cast<std::uint64_t>(got);
            const auto datagram = net::read_datagram(net::ByteView(buffer.data(), static_cast<std::size_t>(got)));
            if (!datagram || datagram->token == 0 || datagram->kind == net::DatagramKind::answer) continue;
            ConnectionId connection = 0;
            {
                std::lock_guard lock(udp_mutex);
                for (auto& [id, peer] : peers) {
                    if (peer.token != datagram->token) continue;
                    connection = id;
                    peer.address = from;
                    peer.size = size;
                    peer.heard = steady_seconds();
                    break;
                }
            }
            if (connection == 0) continue;
            if (datagram->kind == net::DatagramKind::hello) {
                const auto answer = net::make_datagram(net::DatagramKind::answer, datagram->token);
                ::sendto(udp, reinterpret_cast<const char*>(answer.data()), static_cast<int>(answer.size()), 0,
                         reinterpret_cast<const sockaddr*>(&from), size);
                continue;
            }
            // A package: only the trains' motion and the voice come this way.
            const auto frame = datagram->payload;
            if (frame.size() < 6) continue;
            const auto package = static_cast<std::uint16_t>(frame[0] | (frame[1] << 8));
            const auto length = static_cast<std::uint32_t>(frame[2]) | (static_cast<std::uint32_t>(frame[3]) << 8) |
                                (static_cast<std::uint32_t>(frame[4]) << 16) | (static_cast<std::uint32_t>(frame[5]) << 24);
            if (length != frame.size() || (package != 0x45EE && package != 0x45DE)) continue;
            NetEvent event{.kind = NetEvent::Kind::package, .connection = connection, .id = package};
            event.body.assign(frame.begin() + 6, frame.end());
            push(std::move(event));
        }
    }

    // A connection thread: detached, counted so stop() can wait for it.
    template <class Body>
    void start(Body body) {
        ++live;
        std::thread([this, body = std::move(body)]() mutable {
            body();
            --live;
        }).detach();
    }

    void push(NetEvent event) {
        std::lock_guard lock(mutex);
        events.push_back(std::move(event));
    }

    void reader(const ConnectionId id, const std::shared_ptr<Connection> connection) {
        core::name_this_thread(("network: reading connection " + std::to_string(id)).c_str());
        bool first = true;
        std::string why;
        for (;;) {
            std::uint8_t head[6];
            if (!read_exact(connection->socket, head, sizeof head, why)) break;
            const auto package = static_cast<std::uint16_t>(head[0] | (head[1] << 8));
            const auto length = static_cast<std::uint32_t>(head[2]) | (static_cast<std::uint32_t>(head[3]) << 8) |
                                (static_cast<std::uint32_t>(head[4]) << 16) | (static_cast<std::uint32_t>(head[5]) << 24);
            // RTS drops a user whose package is too long or too short (0x47FF).
            const auto limit = !first ? package_limit : package == 0x4500 ? console_login_limit : login_limit;
            if (length < 6 || length > limit) {
                why = trf("package 0x%04X of %u bytes: not between 6 and %u", static_cast<unsigned>(package), static_cast<unsigned>(length),
                          static_cast<unsigned>(limit));
                break;
            }
            NetEvent event{.kind = NetEvent::Kind::package, .connection = id, .id = package};
            event.body.resize(length - 6);
            if (!event.body.empty() && !read_exact(connection->socket, event.body.data(), event.body.size(), why)) break;
            first = false;
            bytes_in += length;
            ++packages_in;
            push(std::move(event));
        }
        {
            std::lock_guard lock(connection->mutex);
            // The sender's end (the server closed it, a send failed) is the
            // reason; the reader only saw the socket shut after it.
            if (!connection->why.empty()) why = connection->why;
            connection->gone = true;
            connection->closing = true;
        }
        connection->wake.notify_all();
        push({.kind = NetEvent::Kind::closed, .connection = id, .why = std::move(why)});
    }

    void sender(const ConnectionId id, const std::shared_ptr<Connection> connection) {
        core::name_this_thread(("network: sending to connection " + std::to_string(id)).c_str());
        std::string why;
        for (;;) {
            net::Bytes next;
            {
                std::unique_lock lock(connection->mutex);
                connection->wake.wait(lock, [&] { return !connection->queue.empty() || connection->closing; });
                if (connection->queue.empty() || connection->gone) {
                    if (!connection->gone) why = tr("closed by the server");
                    break;
                }
                while (!connection->queue.empty() && (next.empty() || next.size() + connection->queue.front().size() <= send_batch)) {
                    auto& front = connection->queue.front();
                    connection->queued_bytes -= std::min(connection->queued_bytes, front.size());
                    next.insert(next.end(), front.begin(), front.end());
                    connection->queue.pop_front();
                }
            }
            if (!write_all(connection->socket, next.data(), next.size(), why)) break;
            bytes_out += next.size();
        }
        if (!why.empty()) {
            std::lock_guard lock(connection->mutex);
            if (connection->why.empty()) connection->why = why;
        }
        // Ends the reader too (it may be waiting for data).
        shut(connection->socket);
    }

    void accept_loop() {
        core::name_this_thread("network: accepting");
        while (running) {
            sockaddr_storage address{};
            socklen_t size = sizeof address;
            const Socket s = ::accept(listener, reinterpret_cast<sockaddr*>(&address), &size);
            if (s == no_socket) {
                if (!running) break;
                continue;
            }
            int on = 1;
            setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
            auto connection = std::make_shared<Connection>();
            connection->socket = s;
            std::lock_guard lock(mutex);
            const auto id = next_id++;
            connections[id] = connection;
            events.push_back({.kind = NetEvent::Kind::connected, .connection = id, .address = address_text(address)});
            start([this, id, connection] { reader(id, connection); });
            start([this, id, connection] { sender(id, connection); });
        }
    }
};

TcpServer::TcpServer() : impl_(std::make_unique<Impl>()) {}

TcpServer::~TcpServer() { stop(); }

bool TcpServer::listen(const std::uint16_t port, std::string& error, const bool local) {
    if (!network_ready()) {
        error = tr("the network could not start");
        return false;
    }
    auto& impl = *impl_;
    // IPv6 with IPv4 mapped where it works, else IPv4 alone.
    Socket s = local ? no_socket : ::socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
    bool six = s != no_socket;
    if (six) {
        int off = 0;
        setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&off), sizeof off);
        sockaddr_in6 address{};
        address.sin6_family = AF_INET6;
        address.sin6_addr = in6addr_any;
        address.sin6_port = htons(port);
        if (::bind(s, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) {
            close_socket(s);
            six = false;
        }
    }
    if (!six) {
        s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == no_socket) {
            error = tr("no socket");
            return false;
        }
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(local ? INADDR_LOOPBACK : INADDR_ANY);
        address.sin_port = htons(port);
        if (::bind(s, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) {
            close_socket(s);
            error = trf("port %u is taken", static_cast<unsigned>(port));
            return false;
        }
    }
    if (::listen(s, 16) != 0) {
        close_socket(s);
        error = tr("cannot listen");
        return false;
    }
    sockaddr_storage bound{};
    socklen_t size = sizeof bound;
    getsockname(s, reinterpret_cast<sockaddr*>(&bound), &size);
    impl.bound_port = bound.ss_family == AF_INET6 ? ntohs(reinterpret_cast<const sockaddr_in6&>(bound).sin6_port)
                                                  : ntohs(reinterpret_cast<const sockaddr_in&>(bound).sin_port);
    impl.listener = s;
    impl.running = true;
    impl.acceptor = std::thread([&impl] { impl.accept_loop(); });
    // UDP on the same number (the positions by UDP); without it, TCP alone.
    {
        Socket u = local ? no_socket : ::socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
        bool bound = false;
        if (u != no_socket) {
            int off = 0;
            setsockopt(u, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&off), sizeof off);
            sockaddr_in6 address{};
            address.sin6_family = AF_INET6;
            address.sin6_addr = in6addr_any;
            address.sin6_port = htons(impl.bound_port);
            bound = ::bind(u, reinterpret_cast<const sockaddr*>(&address), sizeof address) == 0;
            if (!bound) close_socket(u);
        }
        if (!bound) {
            u = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (u != no_socket) {
                sockaddr_in address{};
                address.sin_family = AF_INET;
                address.sin_addr.s_addr = htonl(local ? INADDR_LOOPBACK : INADDR_ANY);
                address.sin_port = htons(impl.bound_port);
                bound = ::bind(u, reinterpret_cast<const sockaddr*>(&address), sizeof address) == 0;
                if (!bound) close_socket(u);
            }
        }
        if (bound) {
            impl.udp = u;
            impl.udp_reader = std::thread([&impl] { impl.datagram_loop(); });
        }
    }
    return true;
}

void TcpServer::offer_datagrams(const ConnectionId to, const std::uint64_t token) {
    std::lock_guard lock(impl_->udp_mutex);
    if (token == 0) {
        impl_->peers.erase(to);
    } else {
        impl_->peers[to] = Impl::Peer{.token = token};
    }
}

bool TcpServer::send_datagram(const ConnectionId to, const net::Bytes& bytes) {
    auto& impl = *impl_;
    if (impl.udp == no_socket) return false;
    std::lock_guard lock(impl.udp_mutex);
    const auto it = impl.peers.find(to);
    if (it == impl.peers.end() || steady_seconds() - it->second.heard > net::datagram_silence) return false;
    const auto datagram = net::make_datagram(net::DatagramKind::package, it->second.token, bytes);
    if (datagram.size() > net::datagram_largest) return false;
    const bool sent = ::sendto(impl.udp, reinterpret_cast<const char*>(datagram.data()), static_cast<int>(datagram.size()), 0,
                               reinterpret_cast<const sockaddr*>(&it->second.address), it->second.size) == static_cast<int>(datagram.size());
    if (sent) impl.bytes_out += datagram.size();
    return sent;
}

TcpStats TcpServer::stats() const {
    auto& impl = *impl_;
    TcpStats s{.bytes_in = impl.bytes_in.load(), .bytes_out = impl.bytes_out.load(), .packages_in = impl.packages_in.load()};
    std::lock_guard lock(impl.mutex);
    s.connections = impl.connections.size();
    for (const auto& [id, connection] : impl.connections) {
        std::lock_guard connection_lock(connection->mutex);
        s.waiting += connection->queue.size();
        s.waiting_bytes += connection->queued_bytes;
        if (connection->queued_bytes > s.most_waiting_bytes) {
            s.most_waiting_bytes = connection->queued_bytes;
            s.most_waiting = id;
        }
    }
    return s;
}

std::uint16_t TcpServer::datagram_port() const {
    return impl_->udp != no_socket ? impl_->bound_port : std::uint16_t{0};
}

std::uint16_t TcpServer::port() const noexcept { return impl_->bound_port; }

std::vector<NetEvent> TcpServer::take_events() {
    std::lock_guard lock(impl_->mutex);
    auto events = std::move(impl_->events);
    impl_->events.clear();
    // Connections whose reader has ended are no longer needed here.
    for (auto it = impl_->connections.begin(); it != impl_->connections.end();) {
        bool done = false;
        {
            std::lock_guard connection_lock(it->second->mutex);
            done = it->second->gone && it->second->queue.empty();
        }
        if (done) {
            std::lock_guard udp_lock(impl_->udp_mutex);
            impl_->peers.erase(it->first);
        }
        it = done ? impl_->connections.erase(it) : std::next(it);
    }
    return events;
}

void TcpServer::send(const ConnectionId to, net::Bytes bytes) {
    std::shared_ptr<Impl::Connection> connection;
    {
        std::lock_guard lock(impl_->mutex);
        const auto it = impl_->connections.find(to);
        if (it == impl_->connections.end()) return;
        connection = it->second;
    }
    std::string note;
    {
        std::lock_guard lock(connection->mutex);
        if (connection->closing) return;
        // The older one goes, the newer one is queued in its own turn: put in
        // the older one's place it could come before what was sent between
        // (a world sent whole lost its train's place to before its start).
        if (const auto key = connection->queue.empty() ? 0 : superseding_key(bytes); key != 0) {
            for (auto it = connection->queue.begin(); it != connection->queue.end(); ++it) {
                if (superseding_key(*it) == key) {
                    connection->queued_bytes -= std::min(connection->queued_bytes, it->size());
                    connection->queue.erase(it);
                    break;
                }
            }
        }
        connection->queued_bytes += bytes.size();
        connection->queue.push_back(std::move(bytes));
        if (connection->marks_told < std::size(queue_marks) && connection->queued_bytes >= queue_marks[connection->marks_told]) {
            ++connection->marks_told;
            note = trf("%.0f MB in %zu packages wait to be sent: the player's link is slower than what goes to him",
                       connection->queued_bytes / 1048576.0, connection->queue.size());
        }
    }
    connection->wake.notify_all();
    if (!note.empty()) impl_->push({.kind = NetEvent::Kind::note, .connection = to, .why = std::move(note)});
}

void TcpServer::close(const ConnectionId to) {
    std::shared_ptr<Impl::Connection> connection;
    {
        std::lock_guard lock(impl_->mutex);
        const auto it = impl_->connections.find(to);
        if (it == impl_->connections.end()) return;
        connection = it->second;
    }
    {
        std::lock_guard lock(connection->mutex);
        connection->closing = true;
    }
    connection->wake.notify_all();
}

void TcpServer::stop() {
    auto& impl = *impl_;
    if (impl.running.exchange(false)) {
        close_socket(impl.listener);
        impl.listener = no_socket;
    }
    if (impl.acceptor.joinable()) impl.acceptor.join();
    if (impl.udp_reader.joinable()) impl.udp_reader.join();
    if (impl.udp != no_socket) {
        close_socket(impl.udp);
        impl.udp = no_socket;
    }
    {
        std::lock_guard lock(impl.mutex);
        for (auto& [_, connection] : impl.connections) {
            {
                std::lock_guard connection_lock(connection->mutex);
                connection->closing = true;
                connection->gone = true;
            }
            connection->wake.notify_all();
            shut(connection->socket);
        }
    }
    // The threads end once their sockets are shut (at most a few seconds).
    for (int i = 0; i < 500 && impl.live > 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    std::lock_guard lock(impl.mutex);
    impl.connections.clear();
}

} // namespace openrts::server
