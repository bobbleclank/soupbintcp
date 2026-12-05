#include "bc/soup/rw_packets.h"

#include "bc/soup/packing.h"

#include <cstdlib>
#include <cstring>
#include <utility>

namespace bc::soup {

namespace {

std::size_t checked_payload_size(std::size_t payload_size) {
  if (payload_size > max_payload_size)
    std::abort();
  return payload_size;
}

} // namespace

Buffer::Buffer(std::size_t size)
    // NOLINTNEXTLINE(*-avoid-c-arrays): Dynamically-allocated array
    : data_(std::make_unique<std::byte[]>(size)), size_(size) {}

Buffer::Buffer(std::size_t size, For_overwrite)
    // NOLINTNEXTLINE(*-avoid-c-arrays): Dynamically-allocated array
    : data_(std::make_unique_for_overwrite<std::byte[]>(size)), size_(size) {}

Buffer::Buffer(Buffer&& other) noexcept
    : data_(std::move(other.data_)), size_(std::exchange(other.size_, 0)) {}

Buffer& Buffer::operator=(Buffer&& other) noexcept {
  data_ = std::move(other.data_);
  size_ = std::exchange(other.size_, 0);
  return *this;
}

Buffer Buffer::clone() const {
  if (!data_)
    return Buffer();
  Buffer copy(size_);
  std::memcpy(copy.data_.get(), data_.get(), size_);
  return copy;
}

Read_packet::Read_packet(Read_packet&& other) noexcept
    : header_(std::exchange(other.header_, {})),
      payload_(std::move(other.payload_)) {}

Read_packet& Read_packet::operator=(Read_packet&& other) noexcept {
  header_ = std::exchange(other.header_, {});
  payload_ = std::move(other.payload_);
  return *this;
}

std::uint16_t Read_packet::packet_size() const {
  std::uint16_t size = 0;
  unpack(size, header_.data());
  return size;
}

Read_packet::Resize_result Read_packet::resize_payload() {
  payload_ = Buffer();
  const auto packet_size = this->packet_size();
  if (packet_size < packet_type_length)
    return Resize_result::malformed_header;
  if (packet_size == packet_type_length)
    return Resize_result::empty_payload;
  payload_ = Buffer(packet_size - packet_type_length, Buffer::for_overwrite);
  return Resize_result::resized;
}

Write_packet::Write_packet(char packet_type) : Write_packet(packet_type, 0) {}

Write_packet::Write_packet(char packet_type, std::size_t payload_size)
    : packet_(packet_header_length + checked_payload_size(payload_size)) {
  const auto packet_size =
      static_cast<std::uint16_t>(packet_type_length + payload_size);
  pack(packet_size, packet_.data());
  // packet_ sized above
  // NOLINTNEXTLINE(*-pro-bounds-avoid-unchecked-container-access)
  packet_[packet_size_length] = static_cast<std::byte>(packet_type);
}

Write_packet::Write_packet(char packet_type, const void* payload_data,
                           std::size_t payload_size)
    : Write_packet(packet_type, payload_size) {
  // NOLINTNEXTLINE(*-pro-bounds-pointer-arithmetic): Payload location
  std::memcpy(packet_.data() + packet_header_length, payload_data,
              payload_size);
}

Write_packet Write_packet::clone() const {
  Write_packet copy;
  copy.packet_ = packet_.clone();
  return copy;
}

std::uint16_t Write_packet::packet_size() const {
  assert(packet_.data());
  std::uint16_t size = 0;
  unpack(size, packet_.data());
  return size;
}

Write_packet::Resize_result
Write_packet::resize_payload(std::size_t payload_size) {
  assert(packet_.data());
  if (payload_size > payload_capacity())
    return Resize_result::no_capacity;
  const auto packet_size =
      static_cast<std::uint16_t>(packet_type_length + payload_size);
  pack(packet_size, packet_.data());
  return Resize_result::resized;
}

namespace detail {

Write_error validate_payload(const void* data, std::size_t size) {
  if (size == 0)
    return Write_error::empty_payload;
  if (!data)
    return Write_error::null_buffer;
  if (size > max_payload_size)
    return Write_error::payload_too_big;
  return Write_error::none;
}

Write_error validate_packet(const Write_packet& packet) {
  if (!packet.data())
    return Write_error::null_buffer;
  if (packet.payload_size() == 0)
    return Write_error::empty_payload;
  return Write_error::none;
}

} // namespace detail

} // namespace bc::soup
