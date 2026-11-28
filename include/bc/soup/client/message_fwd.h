#ifndef INCLUDE_BC_SOUP_CLIENT_MESSAGE_FWD_H
#define INCLUDE_BC_SOUP_CLIENT_MESSAGE_FWD_H

namespace bc::soup {

template <typename Packet>
class Basic_message;
template <typename Packet>
struct Basic_send_result;

struct Unsequenced_data_packet;

} // namespace bc::soup

namespace bc::soup::client {

using Message = Basic_message<Unsequenced_data_packet>;
using Send_result = Basic_send_result<Unsequenced_data_packet>;

} // namespace bc::soup::client

#endif
