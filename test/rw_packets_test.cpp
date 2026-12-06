#include "bc/soup/rw_packets.h"

#include "bc/soup/constants.h"
#include "bc/soup/types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>

#include <arpa/inet.h>

#include <gtest/gtest.h>

using namespace bc::soup;

namespace {

// NOLINTBEGIN(clang-analyzer-cplusplus.Move)

void assert_empty(const Buffer& b) {
  ASSERT_EQ(b.data(), nullptr);
  ASSERT_EQ(b.size(), 0u);
}

// NOLINTEND(clang-analyzer-cplusplus.Move)

void assert_non_empty(const Buffer& b, std::size_t size) {
  ASSERT_NE(b.data(), nullptr);
  ASSERT_EQ(b.size(), size);
}

void assert_non_empty(const Buffer& b, std::size_t size, const void* data) {
  assert_non_empty(b, size);
  ASSERT_EQ(std::memcmp(b.data(), data, size), 0);
}

} // namespace

TEST(Buffer, default_constructor) {
  Buffer b;
  assert_empty(b);
}

TEST(Buffer, size_constructor) {
  {
    Buffer b(0);
    assert_non_empty(b, 0);
  }
  {
    constexpr auto size = 5;
    std::array<unsigned char, size> arr = {};

    Buffer b(size);
    assert_non_empty(b, size, arr.data());
  }
}

TEST(Buffer, for_overwrite_constructor) {
  {
    Buffer b(0, Buffer::for_overwrite);
    assert_non_empty(b, 0);
  }
  {
    constexpr auto size = 5;
    Buffer b(size, Buffer::for_overwrite);
    assert_non_empty(b, size);
  }
}

TEST(Buffer, move_constructor) {
  {
    Buffer b1;
    Buffer b2(std::move(b1));
    assert_empty(b1);
    assert_empty(b2);
  }
  {
    Buffer b1(0);
    Buffer b2(std::move(b1));
    assert_empty(b1);
    assert_non_empty(b2, 0);
  }
  {
    constexpr auto size = 5;
    Buffer b1(size);
    Buffer b2(std::move(b1));
    assert_empty(b1);
    assert_non_empty(b2, size);
  }
}

TEST(Buffer, move_assignment) {
  {
    Buffer b1;
    Buffer b2;
    b2 = std::move(b1);
    assert_empty(b1);
    assert_empty(b2);
  }
  {
    Buffer b1(0);
    Buffer b2;
    b2 = std::move(b1);
    assert_empty(b1);
    assert_non_empty(b2, 0);
  }
  {
    constexpr auto size = 5;
    Buffer b1(size);
    Buffer b2;
    b2 = std::move(b1);
    assert_empty(b1);
    assert_non_empty(b2, size);
  }
  {
    constexpr auto size = 11;
    Buffer b1;
    Buffer b2(size);
    b2 = std::move(b1);
    assert_empty(b1);
    assert_empty(b2);
  }
  {
    constexpr auto size1 = 5;
    constexpr auto size2 = 11;
    Buffer b1(size1);
    Buffer b2(size2);
    b2 = std::move(b1);
    assert_empty(b1);
    assert_non_empty(b2, size1);
  }
}

TEST(Buffer, self_move_assignment) {
  // Move through a reference to avoid -Wself-move
  {
    Buffer b;
    Buffer& alias = b;
    b = std::move(alias);
    assert_empty(b);
  }
  {
    Buffer b(0);
    const auto* data = b.data();
    Buffer& alias = b;
    b = std::move(alias);
    assert_non_empty(b, 0);
    ASSERT_EQ(b.data(), data);
  }
  {
    constexpr auto size = 5;
    Buffer b(size);
    const auto* data = b.data();
    Buffer& alias = b;
    b = std::move(alias);
    assert_non_empty(b, size);
    ASSERT_EQ(b.data(), data);
  }
}

TEST(Buffer, clone) {
  {
    Buffer b1;
    Buffer b2 = b1.clone();
    assert_empty(b1);
    assert_empty(b2);
  }
  {
    Buffer b1(0);
    Buffer b2 = b1.clone();
    assert_non_empty(b1, 0);
    assert_non_empty(b2, 0);
  }
  {
    std::string_view sv = "hello";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 5u);

    Buffer b1(size);
    std::memcpy(b1.data(), data, size);
    Buffer b2 = b1.clone();
    assert_non_empty(b1, size, data);
    assert_non_empty(b2, size, data);

    std::string_view sv2 = "world";
    const auto* data2 = sv2.data();
    ASSERT_EQ(sv2.size(), size);

    std::memcpy(b2.data(), data2, size);
    assert_non_empty(b1, size, data);
    assert_non_empty(b2, size, data2);
  }
}

TEST(Buffer, data) {
  std::string_view sv = "hello";
  const auto* data = sv.data();
  auto size = sv.size();
  ASSERT_EQ(size, 5u);

  Buffer b(size);
  std::memcpy(b.data(), data, size);
  const Buffer& r = b;
  ASSERT_EQ(std::memcmp(r.data(), data, size), 0);
}

TEST(Buffer, subscript_operator) {
  // To test subscript operator
  // NOLINTBEGIN(*-pro-bounds-avoid-unchecked-container-access)
  constexpr auto size = 5;
  Buffer b(size);
  b[0] = std::byte('h');
  b[1] = std::byte('e');
  b[2] = std::byte('l');
  b[3] = std::byte('l');
  b[4] = std::byte('o');
  const Buffer& r = b;
  ASSERT_EQ(r[0], std::byte('h'));
  ASSERT_EQ(r[1], std::byte('e'));
  ASSERT_EQ(r[2], std::byte('l'));
  ASSERT_EQ(r[3], std::byte('l'));
  ASSERT_EQ(r[4], std::byte('o'));
  // To test subscript operator
  // NOLINTEND(*-pro-bounds-avoid-unchecked-container-access)
}

namespace {

void write_header(Read_packet& p, std::size_t size, char packet_type) {
  auto* ptr = static_cast<unsigned char*>(p.header_data());
  auto packet_size = static_cast<std::uint16_t>(size);
  packet_size = htons(packet_size);
  std::memcpy(ptr, &packet_size, sizeof(packet_size));
  // NOLINTNEXTLINE(*-pro-bounds-pointer-arithmetic): Packet type location
  std::memcpy(ptr + sizeof(packet_size), &packet_type, sizeof(packet_type));
}

void write_payload(Read_packet& p, char packet_type, std::size_t payload_size,
                   const void* payload_data) {
  write_header(p, 1 + payload_size, packet_type);
  auto resize_result = p.resize_payload();
  if (resize_result == Read_packet::Resize_result::resized)
    std::memcpy(p.payload_data(), payload_data, p.payload_size());
}

// NOLINTBEGIN(clang-analyzer-cplusplus.Move)

void assert_empty(const Read_packet& p, std::size_t packet_size,
                  char packet_type) {
  ASSERT_EQ(p.packet_size(), packet_size);
  ASSERT_EQ(p.packet_type(), packet_type);
  ASSERT_EQ(p.payload_data(), nullptr);
  ASSERT_EQ(p.payload_size(), 0u);
}

void assert_empty(const Read_packet& p) {
  assert_empty(p, 0, '\0');
}

// NOLINTEND(clang-analyzer-cplusplus.Move)

void assert_non_empty(const Read_packet& p, char packet_type,
                      std::size_t payload_size) {
  ASSERT_EQ(p.packet_size(), 1 + payload_size);
  ASSERT_EQ(p.packet_type(), packet_type);
  ASSERT_NE(p.payload_data(), nullptr);
  ASSERT_EQ(p.payload_size(), payload_size);
}

void assert_non_empty(const Read_packet& p, char packet_type,
                      std::size_t payload_size, const void* payload_data) {
  assert_non_empty(p, packet_type, payload_size);
  ASSERT_EQ(std::memcmp(p.payload_data(), payload_data, payload_size), 0);
}

} // namespace

TEST(Read_packet, default_constructor) {
  Read_packet p;
  ASSERT_NE(p.header_data(), nullptr);
  constexpr auto header_size = p.header_size();
  ASSERT_EQ(header_size, 3u);
  assert_empty(p);
}

TEST(Read_packet, header) {
  constexpr auto size = 5;
  Read_packet p;
  write_header(p, 1 + size, 'a');
  assert_empty(p, 1 + size, 'a');
}

TEST(Read_packet, move_constructor) {
  {
    Read_packet p1;
    Read_packet p2(std::move(p1));
    assert_empty(p1);
    assert_empty(p2);
  }
  {
    constexpr auto size = 5;
    Read_packet p1;
    write_header(p1, 1 + size, 'a');
    Read_packet p2(std::move(p1));
    assert_empty(p1);
    assert_empty(p2, 1 + size, 'a');
  }
  {
    std::string_view sv = "hello";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 5u);

    Read_packet p1;
    write_payload(p1, 'a', size, data);
    Read_packet p2(std::move(p1));
    assert_empty(p1);
    assert_non_empty(p2, 'a', size, data);
  }
}

TEST(Read_packet, move_assignment) {
  {
    Read_packet p1;
    Read_packet p2;
    p2 = std::move(p1);
    assert_empty(p1);
    assert_empty(p2);
  }
  {
    constexpr auto size = 5;
    Read_packet p1;
    write_header(p1, 1 + size, 'a');
    Read_packet p2;
    p2 = std::move(p1);
    assert_empty(p1);
    assert_empty(p2, 1 + size, 'a');
  }
  {
    std::string_view sv = "hello";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 5u);

    Read_packet p1;
    write_payload(p1, 'a', size, data);
    Read_packet p2;
    p2 = std::move(p1);
    assert_empty(p1);
    assert_non_empty(p2, 'a', size, data);
  }
  {
    std::string_view sv = "HELLO WORLD";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 11u);

    Read_packet p1;
    Read_packet p2;
    write_payload(p2, 'b', size, data);
    p2 = std::move(p1);
    assert_empty(p1);
    assert_empty(p2);
  }
  {
    std::string_view sv = "hello";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 5u);

    std::string_view distinct_initial_value = "HELLO WORLD";

    Read_packet p1;
    write_payload(p1, 'a', size, data);
    Read_packet p2;
    write_payload(p2, 'b', distinct_initial_value.size(),
                  distinct_initial_value.data());
    p2 = std::move(p1);
    assert_empty(p1);
    assert_non_empty(p2, 'a', size, data);
  }
}

TEST(Read_packet, self_move_assignment) {
  // Move through a reference to avoid -Wself-move
  {
    Read_packet p;
    Read_packet& alias = p;
    p = std::move(alias);
    assert_empty(p);
  }
  {
    constexpr auto size = 5;
    Read_packet p;
    write_header(p, 1 + size, 'a');
    Read_packet& alias = p;
    p = std::move(alias);
    assert_empty(p, 1 + size, 'a');
  }
  {
    std::string_view sv = "hello";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 5u);

    Read_packet p;
    write_payload(p, 'a', size, data);
    const auto* payload_data = p.payload_data();
    Read_packet& alias = p;
    p = std::move(alias);
    assert_non_empty(p, 'a', size, data);
    ASSERT_EQ(p.payload_data(), payload_data);
  }
}

TEST(Read_packet, resize_payload) {
  std::string_view sv = "hello";
  const auto* data = sv.data();
  auto size = sv.size();
  ASSERT_EQ(size, 5u);
  {
    Read_packet p;
    ASSERT_EQ(p.resize_payload(), Read_packet::Resize_result::malformed_header);
    assert_empty(p);
  }
  {
    Read_packet p;
    write_header(p, 1 + 0, 'a');
    ASSERT_EQ(p.resize_payload(), Read_packet::Resize_result::empty_payload);
    assert_empty(p, 1, 'a');
  }
  {
    Read_packet p;
    write_header(p, 1 + 1, 'a');
    ASSERT_EQ(p.resize_payload(), Read_packet::Resize_result::resized);
    assert_non_empty(p, 'a', 1);
  }
  {
    Read_packet p;
    write_header(p, 1 + max_payload_size, 'a');
    ASSERT_EQ(p.resize_payload(), Read_packet::Resize_result::resized);
    assert_non_empty(p, 'a', max_payload_size);
  }
  {
    Read_packet p;
    write_payload(p, 'a', size, data);
    write_header(p, 0 + 0, 'b');
    ASSERT_EQ(p.resize_payload(), Read_packet::Resize_result::malformed_header);
    assert_empty(p, 0, 'b');
  }
  {
    Read_packet p;
    write_payload(p, 'a', size, data);
    write_header(p, 1 + 0, 'b');
    ASSERT_EQ(p.resize_payload(), Read_packet::Resize_result::empty_payload);
    assert_empty(p, 1, 'b');
  }
  {
    Read_packet p;
    write_payload(p, 'a', size, data);
    write_header(p, 1 + 1, 'b');
    ASSERT_EQ(p.resize_payload(), Read_packet::Resize_result::resized);
    assert_non_empty(p, 'b', 1);
  }
}

TEST(Read_packet, payload) {
  std::string_view sv = "hello";
  const auto* data = sv.data();
  auto size = sv.size();
  ASSERT_EQ(size, 5u);

  Read_packet p;
  write_payload(p, 'a', size, data);
  assert_non_empty(p, 'a', size, data);
}

namespace {

// NOLINTBEGIN(clang-analyzer-cplusplus.Move)

void assert_empty(const Write_packet& p) {
  ASSERT_EQ(p.payload_capacity(), 0u);
  ASSERT_EQ(p.data(), nullptr);
}

// NOLINTEND(clang-analyzer-cplusplus.Move)

void assert_non_empty(const Write_packet& p, char packet_type,
                      std::size_t payload_capacity, std::size_t payload_size) {
  ASSERT_EQ(p.payload_capacity(), payload_capacity);
  ASSERT_NE(p.data(), nullptr);
  ASSERT_EQ(p.packet_size(), 1 + payload_size);
  ASSERT_EQ(p.packet_type(), packet_type);
  ASSERT_EQ(p.payload_size(), payload_size);
  ASSERT_EQ(p.size(), 3 + payload_size);
}

void assert_non_empty(const Write_packet& p, char packet_type,
                      std::size_t payload_capacity, std::size_t payload_size,
                      const void* payload_data) {
  assert_non_empty(p, packet_type, payload_capacity, payload_size);
  ASSERT_EQ(std::memcmp(p.payload_data(), payload_data, payload_size), 0);
}

} // namespace

TEST(Write_packet, default_constructor) {
  Write_packet p;
  assert_empty(p);
}

TEST(Write_packet, empty_payload_constructor) {
  Write_packet p('a');
  assert_non_empty(p, 'a', 0, 0);
}

TEST(Write_packet, allocate_payload_constructor) {
  {
    Write_packet p('a', 0);
    assert_non_empty(p, 'a', 0, 0);
  }
  {
    constexpr auto size = 1;
    Write_packet p('a', size);
    assert_non_empty(p, 'a', size, size);
  }
  {
    constexpr auto size = 5;
    std::array<unsigned char, size> arr = {};

    Write_packet p('a', size);
    // Payload zeroed
    assert_non_empty(p, 'a', size, size, arr.data());
  }
  {
    Write_packet p('a', max_payload_size);
    assert_non_empty(p, 'a', max_payload_size, max_payload_size);
  }
}

TEST(Write_packet_DeathTest, allocate_payload_constructor) {
  ASSERT_DEATH(Write_packet p('a', max_payload_size + 1), "");
}

TEST(Write_packet, write_payload_constructor) {
  {
    std::string_view sv = "";
    const auto* data = sv.data();
    ASSERT_NE(data, nullptr);

    Write_packet p('a', data, 0);
    assert_non_empty(p, 'a', 0, 0);
  }
  {
    std::string_view sv = "h";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 1u);

    Write_packet p('a', data, size);
    assert_non_empty(p, 'a', size, size, data);
  }
  {
    std::string_view sv = "hello";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 5u);

    Write_packet p('a', data, size);
    assert_non_empty(p, 'a', size, size, data);
  }
  {
    std::string str(max_payload_size, 'o');
    const auto* data = str.data();
    ASSERT_EQ(str.size(), max_payload_size);

    Write_packet p('a', data, max_payload_size);
    assert_non_empty(p, 'a', max_payload_size, max_payload_size, data);
  }
}

TEST(Write_packet_DeathTest, write_payload_constructor) {
  std::string str(max_payload_size + 1, 'o');
  const auto* data = str.data();
  ASSERT_EQ(str.size(), max_payload_size + 1);

  ASSERT_DEATH(Write_packet p('a', data, max_payload_size + 1), "");
}

TEST(Write_packet, move_constructor) {
  {
    Write_packet p1;
    Write_packet p2(std::move(p1));
    assert_empty(p1);
    assert_empty(p2);
  }
  {
    Write_packet p1('a');
    Write_packet p2(std::move(p1));
    assert_empty(p1);
    assert_non_empty(p2, 'a', 0, 0);
  }
  {
    std::string_view sv = "hello";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 5u);

    Write_packet p1('a', data, size);
    Write_packet p2(std::move(p1));
    assert_empty(p1);
    assert_non_empty(p2, 'a', size, size, data);
  }
  {
    std::string_view sv = "hello world";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 11u);

    Write_packet p1('a', data, size);
    constexpr auto new_size = 5;
    ASSERT_EQ(p1.resize_payload(new_size),
              Write_packet::Resize_result::resized);
    Write_packet p2(std::move(p1));
    assert_empty(p1);
    assert_non_empty(p2, 'a', size, new_size, data);
    // Spare capacity moved
    ASSERT_EQ(std::memcmp(p2.payload_data(), data, size), 0);
  }
}

TEST(Write_packet, move_assignment) {
  {
    Write_packet p1;
    Write_packet p2;
    p2 = std::move(p1);
    assert_empty(p1);
    assert_empty(p2);
  }
  {
    Write_packet p1('a');
    Write_packet p2;
    p2 = std::move(p1);
    assert_empty(p1);
    assert_non_empty(p2, 'a', 0, 0);
  }
  {
    std::string_view sv = "hello";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 5u);

    Write_packet p1('a', data, size);
    Write_packet p2;
    p2 = std::move(p1);
    assert_empty(p1);
    assert_non_empty(p2, 'a', size, size, data);
  }
  {
    std::string_view sv = "hello world";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 11u);

    Write_packet p1('a', data, size);
    constexpr auto new_size = 5;
    ASSERT_EQ(p1.resize_payload(new_size),
              Write_packet::Resize_result::resized);
    Write_packet p2;
    p2 = std::move(p1);
    assert_empty(p1);
    assert_non_empty(p2, 'a', size, new_size, data);
    // Spare capacity moved
    ASSERT_EQ(std::memcmp(p2.payload_data(), data, size), 0);
  }
  {
    std::string_view sv = "HELLO WORLD";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 11u);

    Write_packet p1;
    Write_packet p2('b', data, size);
    p2 = std::move(p1);
    assert_empty(p1);
    assert_empty(p2);
  }
  {
    std::string_view sv = "hello";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 5u);

    std::string_view distinct_initial_value = "HELLO WORLD";

    Write_packet p1('a', data, size);
    Write_packet p2('b', distinct_initial_value.data(),
                    distinct_initial_value.size());
    p2 = std::move(p1);
    assert_empty(p1);
    assert_non_empty(p2, 'a', size, size, data);
  }
}

TEST(Write_packet, self_move_assignment) {
  // Move through a reference to avoid -Wself-move
  {
    Write_packet p;
    Write_packet& alias = p;
    p = std::move(alias);
    assert_empty(p);
  }
  {
    Write_packet p('a');
    const auto* packet_data = p.data();
    Write_packet& alias = p;
    p = std::move(alias);
    assert_non_empty(p, 'a', 0, 0);
    ASSERT_EQ(p.data(), packet_data);
  }
  {
    std::string_view sv = "hello";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 5u);

    Write_packet p('a', data, size);
    const auto* packet_data = p.data();
    Write_packet& alias = p;
    p = std::move(alias);
    assert_non_empty(p, 'a', size, size, data);
    ASSERT_EQ(p.data(), packet_data);
  }
  {
    std::string_view sv = "hello world";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 11u);

    Write_packet p('a', data, size);
    const auto* packet_data = p.data();
    constexpr auto new_size = 5;
    ASSERT_EQ(p.resize_payload(new_size), Write_packet::Resize_result::resized);
    Write_packet& alias = p;
    p = std::move(alias);
    assert_non_empty(p, 'a', size, new_size, data);
    // Spare capacity unchanged
    ASSERT_EQ(std::memcmp(p.payload_data(), data, size), 0);
    ASSERT_EQ(p.data(), packet_data);
  }
}

TEST(Write_packet, clone) {
  {
    Write_packet p1;
    Write_packet p2 = p1.clone();
    assert_empty(p1);
    assert_empty(p2);
  }
  {
    Write_packet p1('a');
    Write_packet p2 = p1.clone();
    assert_non_empty(p1, 'a', 0, 0);
    assert_non_empty(p2, 'a', 0, 0);
    ASSERT_NE(p1.data(), p2.data());
  }
  {
    std::string_view sv = "hello";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 5u);

    Write_packet p1('a', data, size);
    Write_packet p2 = p1.clone();
    assert_non_empty(p1, 'a', size, size, data);
    assert_non_empty(p2, 'a', size, size, data);
    ASSERT_NE(p1.data(), p2.data());

    std::string_view sv2 = "world";
    const auto* data2 = sv2.data();
    ASSERT_EQ(sv2.size(), size);

    std::memcpy(p2.payload_data(), data2, size);
    assert_non_empty(p1, 'a', size, size, data);
    assert_non_empty(p2, 'a', size, size, data2);
  }
  {
    std::string_view sv = "hello world";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 11u);

    Write_packet p1('a', data, size);
    constexpr auto new_size = 5;
    ASSERT_EQ(p1.resize_payload(new_size),
              Write_packet::Resize_result::resized);
    Write_packet p2 = p1.clone();
    assert_non_empty(p1, 'a', size, new_size, data);
    assert_non_empty(p2, 'a', size, new_size, data);
    // Spare capacity cloned
    ASSERT_EQ(std::memcmp(p2.payload_data(), data, size), 0);
    ASSERT_NE(p1.data(), p2.data());
  }
}

TEST(Write_packet_DeathTest, packet_size_on_empty) {
#ifdef NDEBUG
  GTEST_SKIP() << "asserts disabled";
#endif
  Write_packet p;
  ASSERT_DEATH(p.packet_size(), "Assertion");
}

TEST(Write_packet_DeathTest, packet_type_on_empty) {
#ifdef NDEBUG
  GTEST_SKIP() << "asserts disabled";
#endif
  Write_packet p;
  ASSERT_DEATH(p.packet_type(), "Assertion");
}

TEST(Write_packet, resize_payload) {
  {
    Write_packet p('a');
    constexpr auto new_size = 1;
    ASSERT_EQ(p.resize_payload(new_size),
              Write_packet::Resize_result::no_capacity);
    assert_non_empty(p, 'a', 0, 0);
    ASSERT_EQ(p.resize_payload(0), Write_packet::Resize_result::resized);
    assert_non_empty(p, 'a', 0, 0);
  }
  {
    Write_packet p('a', 1);
    constexpr auto new_size = 2;
    ASSERT_EQ(p.resize_payload(new_size),
              Write_packet::Resize_result::no_capacity);
    assert_non_empty(p, 'a', 1, 1);
    ASSERT_EQ(p.resize_payload(1), Write_packet::Resize_result::resized);
    assert_non_empty(p, 'a', 1, 1);
    ASSERT_EQ(p.resize_payload(0), Write_packet::Resize_result::resized);
    assert_non_empty(p, 'a', 1, 0);
  }
  {
    std::string_view sv = "hello world";
    const auto* data = sv.data();
    auto size = sv.size();
    ASSERT_EQ(size, 11u);

    Write_packet p('a', data, size);
    ASSERT_EQ(p.resize_payload(size + 1),
              Write_packet::Resize_result::no_capacity);
    assert_non_empty(p, 'a', size, size, data);
    constexpr auto new_size = 5;
    ASSERT_EQ(p.resize_payload(new_size), Write_packet::Resize_result::resized);
    assert_non_empty(p, 'a', size, new_size, data);
    ASSERT_EQ(p.resize_payload(0), Write_packet::Resize_result::resized);
    assert_non_empty(p, 'a', size, 0);
    ASSERT_EQ(p.resize_payload(size), Write_packet::Resize_result::resized);
    // Spare capacity kept
    assert_non_empty(p, 'a', size, size, data);
  }
  {
    Write_packet p('a', max_payload_size);
    ASSERT_EQ(p.resize_payload(max_payload_size + 1),
              Write_packet::Resize_result::no_capacity);
    assert_non_empty(p, 'a', max_payload_size, max_payload_size);
    ASSERT_EQ(p.resize_payload(0), Write_packet::Resize_result::resized);
    assert_non_empty(p, 'a', max_payload_size, 0);
    ASSERT_EQ(p.resize_payload(max_payload_size),
              Write_packet::Resize_result::resized);
    assert_non_empty(p, 'a', max_payload_size, max_payload_size);
  }
}

TEST(Write_packet_DeathTest, resize_payload_on_empty) {
#ifdef NDEBUG
  GTEST_SKIP() << "asserts disabled";
#endif
  Write_packet p;
  ASSERT_DEATH((void)p.resize_payload(0), "Assertion");
}

TEST(Write_packet, payload_data) {
  std::string_view sv = "hello";
  const auto* data = sv.data();
  auto size = sv.size();
  ASSERT_EQ(size, 5u);

  Write_packet p('a', size);
  std::memcpy(p.payload_data(), data, size);
  assert_non_empty(p, 'a', size, size, data);
}

TEST(Write_packet_DeathTest, payload_data_on_empty) {
#ifdef NDEBUG
  GTEST_SKIP() << "asserts disabled";
#endif
  Write_packet p;
  ASSERT_DEATH(p.payload_data(), "Assertion");
}

TEST(Write_packet_DeathTest, const_payload_data_on_empty) {
#ifdef NDEBUG
  GTEST_SKIP() << "asserts disabled";
#endif
  const Write_packet p;
  ASSERT_DEATH(p.payload_data(), "Assertion");
}

TEST(Write_packet_DeathTest, payload_size_on_empty) {
#ifdef NDEBUG
  GTEST_SKIP() << "asserts disabled";
#endif
  Write_packet p;
  ASSERT_DEATH(p.payload_size(), "Assertion");
}

TEST(Write_packet_DeathTest, size_on_empty) {
#ifdef NDEBUG
  GTEST_SKIP() << "asserts disabled";
#endif
  Write_packet p;
  ASSERT_DEATH(p.size(), "Assertion");
}

TEST(validate, validate_payload) {
  std::string_view sv = "";
  const auto* data = sv.data();
  ASSERT_NE(data, nullptr);

  ASSERT_EQ(detail::validate_payload(nullptr, 0), Write_error::empty_payload);
  ASSERT_EQ(detail::validate_payload(data, 0), Write_error::empty_payload);

  ASSERT_EQ(detail::validate_payload(nullptr, 1), Write_error::null_buffer);
  ASSERT_EQ(detail::validate_payload(data, 1), Write_error::none);

  ASSERT_EQ(detail::validate_payload(nullptr, max_payload_size),
            Write_error::null_buffer);
  ASSERT_EQ(detail::validate_payload(data, max_payload_size),
            Write_error::none);

  ASSERT_EQ(detail::validate_payload(nullptr, max_payload_size + 1),
            Write_error::null_buffer);
  ASSERT_EQ(detail::validate_payload(data, max_payload_size + 1),
            Write_error::payload_too_big);
}

TEST(validate, validate_packet) {
  {
    Write_packet p;
    ASSERT_EQ(detail::validate_packet(p), Write_error::null_buffer);
  }
  {
    Write_packet p('a');
    ASSERT_EQ(detail::validate_packet(p), Write_error::empty_payload);
  }
  {
    Write_packet p('a', 0);
    ASSERT_EQ(detail::validate_packet(p), Write_error::empty_payload);
  }
  {
    constexpr auto size = 1;
    Write_packet p('a', size);
    ASSERT_EQ(detail::validate_packet(p), Write_error::none);
  }
}
