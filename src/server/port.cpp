#include "bc/soup/server/port.h"

#include "bc/soup/constants.h"
#include "bc/soup/logical_packets.h"
#include "bc/soup/rw_packets.h"
#include "bc/soup/server/handler.h"
#include "bc/soup/server/login_reject.h"
#include "bc/soup/server/message.h"
#include "bc/soup/server/tcp_connection.h"
#include "bc/soup/server/types.h"

#include <utility>

namespace bc::soup::server {

Port::Port(std::string_view username, std::string_view password,
           Port_handler* handler)
    : handler_(handler), username_(username), password_(password) {}

void Port::set_handler(Port_handler& handler) {
  handler_ = &handler;
}

void Port::set_debug_banner(std::string_view debug_banner) {
  debug_banner_ = debug_banner;
}

void Port::set_next_sequence_number(std::uint64_t next_sequence_number) {
  next_sequence_number_ = next_sequence_number;
}

Write_error Port::send_message(const void* data, std::size_t size) {
  if (size == 0)
    return Write_error::empty_payload;
  if (!data)
    return Write_error::null_buffer;
  if (size > max_payload_size)
    return Write_error::payload_too_big;

  Write_packet packet(Sequenced_data_packet::packet_type, data, size);
  const auto [error, _] = send_packet(std::move(packet));
  if (error == Write_error::none)
    ++next_sequence_number_;
  return error;
}

Send_result Port::send_message(Message&& message) {
  auto packet = std::move(message).release_packet();

  if (!packet.data())
    return {Write_error::null_buffer, Message(std::move(packet))};
  if (packet.payload_size() == 0)
    return {Write_error::empty_payload, Message(std::move(packet))};

  auto [error, unsent] = send_packet(std::move(packet));
  if (error == Write_error::none)
    ++next_sequence_number_;
  return {error, Message(std::move(unsent))};
}

Write_error Port::send_debug(std::string_view text) {
  if (!connection_)
    return Write_error::disconnected;
  return connection_->send_debug_packet(text);
}

Write_result Port::send_packet(Write_packet&& packet) {
  if (has_session_ended_)
    return {Write_error::session_ended, std::move(packet)};
  if (!connection_)
    return {Write_error::disconnected, std::move(packet)};
  return connection_->send_packet(std::move(packet));
}

bool Port::is_handler_set() const {
  return handler_ != nullptr;
}

expected<Login_accepted_packet, Login_reject> Port::on_login_request(
    Tcp_connection& connection, const Login_request_packet& request,
    std::string_view session, Port*& port, Port_handler*& handler) {
  if (request.password != password_)
    return unexpected(Login_reject(Login_reject_reason::incorrect_password));
  if (has_session_ended_)
    return unexpected(Login_reject(Login_reject_reason::session_ended));
  if (!request.session.empty() && request.session != session)
    return unexpected(Login_reject(Login_reject_reason::invalid_session));

  if (connection_)
    connection_->supersede();
  connection_ = &connection;
  port = this;
  handler = handler_;

  if (request.next_sequence_number != 0 &&
      request.next_sequence_number < next_sequence_number_) {
    next_sequence_number_ = request.next_sequence_number;
  }
  return Login_accepted_packet(session, next_sequence_number_);
}

void Port::end_session() {
  if (has_session_ended_)
    return;
  has_session_ended_ = true;
  if (connection_)
    // Discard write failure: client falls back to the connection close
    (void)connection_->send_packet(
        Write_packet(End_of_session_packet::packet_type));
}

void Port::on_closed(Tcp_connection& connection) {
  if (connection_ == &connection)
    connection_ = nullptr;
}

} // namespace bc::soup::server
