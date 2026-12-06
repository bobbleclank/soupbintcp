#include "bc/soup/client/client.h"
#include "bc/soup/client/connection.h"
#include "bc/soup/client/handler.h"
#include "bc/soup/client/types.h"
#include "bc/soup/expected.h"
#include "bc/soup/logical_packets.h"
#include "bc/soup/types.h"
#include "bc_soup_config.h"
#include "io_context_runner.h"
#include "option_error.h"

#include <asio.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

#include <unistd.h>

using namespace bc;
using namespace std::chrono_literals;

class Connection final : public soup::client::Connection_handler {
public:
  Connection(soup::client::Connection* connection, std::string_view username,
             std::string_view password, std::string_view session)
      : connection_(connection) {
    connection_->set_handler(*this);
    connection_->set_debug_banner("hello from connection");
    if (const auto ec = connection_->set_username(username))
      throw std::system_error(ec, "set_username");
    if (const auto ec = connection_->set_password(password))
      throw std::system_error(ec, "set_password");
    if (const auto ec = connection_->set_session(session))
      throw std::system_error(ec, "set_session");
  }

  void connecting(const asio::ip::tcp::endpoint& ep) override {
    std::println("connecting: endpoint = {}:{}", ep.address().to_string(),
                 ep.port());
  }

  void connect_failure(asio::error_code ec,
                       std::string_view operation) override {
    std::println("connect failure: error = {}:{} {}, operation = {}",
                 ec.category().name(), ec.value(), ec.message(), operation);
  }

  void connect_success(const asio::ip::tcp::endpoint& local_ep,
                       const asio::ip::tcp::endpoint& remote_ep) override {
    std::println(
        "connect success: local endpoint = {}:{}, remote endpoint = {}:{}",
        local_ep.address().to_string(), local_ep.port(),
        remote_ep.address().to_string(), remote_ep.port());
  }

  void logging_in(const soup::Login_request_packet& p) override {
    std::println("logging in: username = {}, password = {}, session = {}, next "
                 "sequence number = {}",
                 p.username, p.password, p.session, p.next_sequence_number);
  }

  void login_failure(soup::client::Login_reject_reason reason) override {
    std::println("login failure: reason = {}", to_string(reason));
  }

  void login_success(const soup::Login_accepted_packet& p) override {
    std::println("login success: session = {}, next sequence number = {}",
                 p.session, p.next_sequence_number);
  }

  void write_buffer_empty() override { std::println("write buffer empty"); }

  void debug(std::string_view text) override {
    std::println("debug: text = {}", text);
  }

  void transport_error(asio::error_code ec,
                       std::string_view operation) override {
    std::println("transport error: error = {}:{} {}, operation = {}",
                 ec.category().name(), ec.value(), ec.message(), operation);
  }

  void protocol_violation(soup::Packet_error error) override {
    std::println("protocol violation: error = {}", to_string(error));
  }

  void disconnect(soup::Disconnect_reason reason) override {
    std::println("disconnect: reason = {}", to_string(reason));
  }

  void reconnect_scheduled(std::chrono::seconds delay) override {
    std::println("reconnect scheduled: delay = {}s", delay.count());
  }

  void send_message() {
    static constexpr std::string_view message = "hello server";
    const auto error =
        connection_->send_message(message.data(), message.size());
    if (error != soup::Write_error::none)
      std::println("send message: error = {}", to_string(error));
  }

private:
  soup::client::Connection* connection_ = nullptr;
};

class Client final : public soup::client::Client_handler {
public:
  explicit Client(asio::io_context& io_context)
      : client_(io_context.get_executor()) {
    client_.set_handler(*this);
  }

  void initialize(std::string_view username, std::string_view password,
                  std::string_view session) {
    const auto address = asio::ip::make_address("127.0.0.1");
    const unsigned short port = 5050;
    const asio::ip::tcp::endpoint ep(address, port);
    const auto result = client_.add_connection(ep);
    if (!result)
      throw std::system_error(result.error(), "add_connection");
    connection_.emplace(*result, username, password, session);
  }

  void sequenced_data(std::uint64_t sequence_number, const void* data,
                      std::size_t size) override {
    const std::string_view message(static_cast<const char*>(data), size);
    std::println("sequenced data: sequence number = {}, data = {}, size = {}",
                 sequence_number, message, size);
  }

  void end_of_session() override { std::println("end of session"); }

  void start() {
    if (const auto ec = client_.start())
      throw std::system_error(ec, "start");
  }

  void send_message() { connection_->send_message(); }

  void send_logout_request() { client_.send_logout_request(); }

  void stop() { client_.stop(); }

private:
  soup::client::Client client_;
  std::optional<Connection> connection_;
};

void run(std::string_view username, std::string_view password,
         std::string_view session) {
  asio::io_context io_context;
  Io_context_runner io_runner(io_context);
  std::atomic<bool> keep_going = true;
  io_runner.set_signal_handler([&keep_going] { keep_going = false; });
  Client client(io_context);
  client.initialize(username, password, session);

  io_runner.start();
  std::this_thread::sleep_for(1s);
  client.start();

  std::println("press enter to send a message, q to quit");
  std::string line;
  while (keep_going && std::getline(std::cin, line)) {
    if (line == "q")
      break;
    asio::post(io_context, [&client] { client.send_message(); });
  }

  client.send_logout_request();
  std::this_thread::sleep_for(1s);
  client.stop();
  std::this_thread::sleep_for(1s);
  io_runner.stop();
}

void display_usage() {
  std::print("usage: bc_soup_client [options]\n"
             "options:\n"
             "  -h  help\n"
             "  -p  password [pass]\n"
             "  -s  session [sess]\n"
             "  -u  username [user]\n"
             "  -v  version\n");
}

void display_version() {
  std::println("version {}.{}", bc_soup_VERSION_MAJOR, bc_soup_VERSION_MINOR);
}

// NOLINTNEXTLINE(*-const-correctness): Standard main signature
int main(int argc, char** argv) {
  const char* username = "user";
  const char* password = "pass";
  const char* session = "sess";

  try {
    int opt = 0;
    while ((opt = getopt(argc, argv, ":hp:s:u:v")) != -1) {
      switch (opt) {
      case 'h':
        display_usage();
        return EXIT_SUCCESS;
      case 'p':
        password = optarg;
        break;
      case 's':
        session = optarg;
        break;
      case 'u':
        username = optarg;
        break;
      case 'v':
        display_version();
        return EXIT_SUCCESS;
      case ':':
        throw Missing_argument(optopt);
      case '?':
      default:
        throw Illegal_option(optopt);
      }
    }
  } catch (const Option_error& e) {
    std::println("{}", e.what());
    return EXIT_FAILURE;
  }

  try {
    run(username, password, session);
  } catch (const std::system_error& e) {
    std::println("system error: {}:{} {}", e.code().category().name(),
                 e.code().value(), e.what());
    return EXIT_FAILURE;
  }

  return EXIT_SUCCESS;
}
