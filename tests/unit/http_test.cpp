#include "platform/http.h"

#include <arpa/inet.h>
#include <dlfcn.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "core/utf.h"
#include "test.h"

using namespace sill;

namespace {

struct Reply {
  std::string data;
  bool reset = false;  // close with a reset after sending
};

// One-connection-at-a-time server on 127.0.0.1. Reply i answers connection i, the last one
// answers any later. It always ends: when stopped, or after a few seconds.
class Server {
 public:
  explicit Server(std::vector<Reply> replies) : replies_(std::move(replies)) {
    listener_ = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    CHECK(listener_ >= 0);
    CHECK(bind(listener_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
    CHECK(listen(listener_, 8) == 0);
    socklen_t length = sizeof(address);
    CHECK(getsockname(listener_, reinterpret_cast<sockaddr*>(&address), &length) == 0);
    port_ = ntohs(address.sin_port);
    thread_ = std::thread([this] { Run(); });
  }

  ~Server() { Stop(); }

  // The server must be stopped before the count is read: it takes the pending connections first.
  int Stop() {
    if (thread_.joinable()) {
      stop_ = true;
      thread_.join();
      close(listener_);
    }
    return connections_;
  }

  std::string Url(const std::string& host, const std::string& path = "/") const {
    return "http://" + host + ":" + std::to_string(port_) + path;
  }

  int port() const { return port_; }

 private:
  void Run() {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (true) {
      pollfd wait{listener_, POLLIN, 0};
      if (poll(&wait, 1, 20) > 0 && (wait.revents & POLLIN)) {
        const int client = accept(listener_, nullptr, nullptr);
        if (client >= 0) Serve(client);
        continue;
      }
      if (stop_ || std::chrono::steady_clock::now() > deadline) return;
    }
  }

  void Serve(int client) {
    timeval limit{2, 0};
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
    std::string request;
    char buffer[1024];
    while (request.find("\r\n\r\n") == std::string::npos) {
      const ssize_t got = recv(client, buffer, sizeof(buffer), 0);
      if (got <= 0) break;
      request.append(buffer, static_cast<size_t>(got));
    }
    const size_t index = static_cast<size_t>(connections_++);
    const Reply& reply = replies_[std::min(index, replies_.size() - 1)];
    size_t sent = 0;
    while (sent < reply.data.size()) {
      const ssize_t put =
          send(client, reply.data.data() + sent, reply.data.size() - sent, MSG_NOSIGNAL);
      if (put <= 0) break;
      sent += static_cast<size_t>(put);
    }
    if (reply.reset) {
      linger now{1, 0};
      setsockopt(client, SOL_SOCKET, SO_LINGER, &now, sizeof(now));
    }
    close(client);
  }

  std::vector<Reply> replies_;
  int listener_ = -1;
  int port_ = 0;
  std::atomic<bool> stop_{false};
  std::atomic<int> connections_{0};
  std::thread thread_;
};

std::string Ok(const std::string& body) {
  return "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) +
         "\r\nConnection: close\r\n\r\n" + body;
}

std::string Redirect(const std::string& to) {
  return "HTTP/1.1 302 Found\r\nLocation: " + to +
         "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
}

std::optional<std::string> Get(const std::string& url, size_t max_bytes = 1000) {
  return Download(FromUtf8(url), max_bytes);
}

}  // namespace

TEST(HttpLibcurlIsThere) {
  void* lib = dlopen("libcurl.so.4", RTLD_NOW | RTLD_LOCAL);
  if (!lib) lib = dlopen("libcurl-gnutls.so.4", RTLD_NOW | RTLD_LOCAL);
  CHECK(lib != nullptr);
}

TEST(HttpGetsABody) {
  Server server({{Ok("hello")}});
  const auto got = Get(server.Url("localhost"));
  CHECK(got.has_value());
  CHECK(got && *got == "hello");
  CHECK(server.Stop() == 1);
}

TEST(HttpExactlyTheLimitPasses) {
  Server server({{Ok("12345")}});
  const auto got = Get(server.Url("localhost"), 5);
  CHECK(got && *got == "12345");
}

TEST(HttpOneByteOverFails) {
  Server server({{Ok("123456")}});
  CHECK(!Get(server.Url("localhost"), 5).has_value());
}

// Large enough to come in several pieces: the limit counts all of them.
TEST(HttpLimitCountsTheWholeBody) {
  const std::string body(300'000, 'x');
  Server server({{Ok(body)}});
  const auto got = Get(server.Url("localhost"), body.size());
  CHECK(got && *got == body);
  CHECK(!Get(server.Url("localhost"), body.size() - 1).has_value());
}

TEST(HttpNotFoundFails) {
  Server server({{"HTTP/1.1 404 Not Found\r\nContent-Length: 2\r\nConnection: close\r\n\r\nno"}});
  CHECK(!Get(server.Url("localhost")).has_value());
}

TEST(HttpShortBodyFails) {
  Server server({{"HTTP/1.1 200 OK\r\nContent-Length: 100\r\nConnection: close\r\n\r\nshort"}});
  CHECK(!Get(server.Url("localhost")).has_value());
}

TEST(HttpResetInTheMiddleFails) {
  Server server(
      {{"HTTP/1.1 200 OK\r\nContent-Length: 100\r\nConnection: close\r\n\r\nhalf", true}});
  CHECK(!Get(server.Url("localhost")).has_value());
}

TEST(HttpRedirectToPlainHttpFails) {
  Server target({{Ok("there")}});
  Server server({{Redirect(target.Url("localhost", "/b"))}});
  CHECK(!Get(server.Url("localhost")).has_value());
  CHECK(server.Stop() == 1);
  CHECK(target.Stop() == 0);
}

// The target does not speak TLS, so the download fails, but only after curl went there.
TEST(HttpRedirectToHttpsIsFollowed) {
  Server target({{Ok("there")}});
  Server server({{Redirect("https://localhost:" + std::to_string(target.port()) + "/")}});
  CHECK(!Get(server.Url("localhost")).has_value());
  CHECK(server.Stop() == 1);
  CHECK(target.Stop() == 1);
}

TEST(HttpRedirectToFileFails) {
  Server server({{Redirect("file:///etc/hostname")}});
  CHECK(!Get(server.Url("localhost")).has_value());
}

TEST(HttpRefusesWithoutConnecting) {
  Server server({{Ok("hello")}});
  CHECK(!Get(server.Url("127.0.0.1")).has_value());
  CHECK(!Get(server.Url("localhost@127.0.0.1")).has_value());
  CHECK(!Get(server.Url("user@localhost")).has_value());
  CHECK(!Get("ftp://localhost:" + std::to_string(server.port()) + "/").has_value());
  CHECK(!Get("file:///etc/hostname").has_value());
  CHECK(!Get("").has_value());
  CHECK(server.Stop() == 0);
}
