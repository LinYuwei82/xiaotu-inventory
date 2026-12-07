#include "api_test_support.h"

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace xiaotu::test_api {

std::string session_cookie(const httplib::Result& result) {
  const std::string header = result->get_header_value("Set-Cookie");
  const std::size_t end = header.find(';');
  return header.substr(0, end == std::string::npos ? header.size() : end);
}

std::string body_field(const httplib::Result& result, const char* key) {
  const auto body = nlohmann::json::parse(result->body);
  return body.value(key, std::string{});
}

std::pair<long long, std::string> post_without_content_length(int port,
                                                              const std::string& path) {
  const auto started = std::chrono::steady_clock::now();
#if defined(_WIN32)
  WSADATA data{};
  WSAStartup(MAKEWORD(2, 2), &data);
  const SOCKET sock = socket(AF_INET, SOCK_STREAM, 0);
  const auto close_socket = [](SOCKET handle) { closesocket(handle); };
  const bool valid = sock != INVALID_SOCKET;
#else
  const int sock = socket(AF_INET, SOCK_STREAM, 0);
  const auto close_socket = [](int handle) { ::close(handle); };
  const bool valid = sock >= 0;
#endif
  std::string first_line;
  if (valid) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<unsigned short>(port));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0) {
      const std::string request = "POST " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
      ::send(sock, request.data(), static_cast<int>(request.size()), 0);
      char buffer[256] = {};
      const int received = static_cast<int>(::recv(sock, buffer, sizeof(buffer) - 1, 0));
      if (received > 0) {
        buffer[received] = '\0';
        first_line.assign(buffer);
        const auto end = first_line.find("\r\n");
        if (end != std::string::npos) first_line.resize(end);
      }
    }
    close_socket(sock);
  }
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - started)
                           .count();
  return {elapsed, first_line};
}

std::int64_t audit_count(xiaotu::Db& db, const std::string& action,
                         const std::string& entity, const std::string& detail_prefix) {
  std::int64_t count = 0;
  db.read([&](xiaotu::Conn& conn) {
    std::string sql = "SELECT COUNT(*) FROM audit_log WHERE action = ?";
    if (!entity.empty()) sql += " AND entity = ?";
    if (!detail_prefix.empty()) sql += " AND detail LIKE ?";
    sql += ";";
    xiaotu::Stmt stmt(conn, sql);
    int index = 1;
    stmt.bind(index++, action);
    if (!entity.empty()) stmt.bind(index++, entity);
    if (!detail_prefix.empty()) stmt.bind(index++, detail_prefix + "%");
    if (stmt.step()) count = stmt.i64(0);
  });
  return count;
}

void open_database(const fs::path& dir) { std::filesystem::create_directories(dir); }

fs::path prepare_database_dir(const fs::path& dir) {
  open_database(dir);
  return dir;
}

std::string scalar_text(xiaotu::Db& db, const std::string& sql) {
  std::string value;
  db.read([&](xiaotu::Conn& conn) {
    xiaotu::Stmt stmt(conn, sql);
    if (stmt.step()) value = stmt.text(0);
  });
  return value;
}

void clear_must_change(xiaotu::Db& db, std::int64_t id) {
  db.write([&](xiaotu::Conn& conn) {
    xiaotu::exec_sql(conn, "UPDATE app_user SET must_change_password = 0 WHERE id = " +
                               std::to_string(id) + ";");
  });
}

ApiContext::ApiContext(const fs::path& data_dir, const std::string& local_token,
                       bool network)
    : dir(prepare_database_dir(data_dir)),
      db(dir / "app.db", 2),
      services(db) {
  xiaotu::migrate(db);
  xiaotu::load_role_permissions(db);
  http = std::make_unique<xiaotu::HttpServer>(
      services,
      xiaotu::ServerInfo{.mode = network ? "server" : "local",
                         .app_name = "小兔进销存",
                         .version = "test",
                         .data_dir = dir.string(),
                         .database_path = (dir / "app.db").string(),
                         .listen_host = network ? "127.0.0.1" : std::string{}},
      local_token);
  if (network) {
    services.users.set_password(1, "Passw0rd!");
    clear_must_change(db, 1);
    services.users.create(xiaotu::UserInput{.username = "backup_viewer",
                                            .display_name = "备份只读",
                                            .role = "viewer",
                                            .active = true,
                                            .password = "Viewer0rd!"});
  }
  port = http->bind("127.0.0.1", 0);
  http->serve_async();
  client = std::make_unique<httplib::Client>("127.0.0.1", port);
}

}  // namespace xiaotu::test_api
