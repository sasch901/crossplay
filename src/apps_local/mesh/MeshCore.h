#pragma once

// Meshtastic's radio protocol, receiving half: the 16-byte frame header, the
// default channel's AES-CTR, and the two payloads this app shows (text and
// node names). Freestanding C++17, so host-tests/mesh can drive it with frames.
//
// Written from the public protocol description, not from Meshtastic's code.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace mesh {

// EU_868 with the LongFast preset: the region has exactly one slot.
constexpr float kFrequencyMhz = 869.525f;
constexpr float kBandwidthKhz = 250.0f;
constexpr uint8_t kSpreadingFactor = 11;
constexpr uint8_t kCodingRate = 5;
constexpr uint8_t kSyncWord = 0x2B;
constexpr uint16_t kPreambleLength = 16;
constexpr const char* kChannelName = "LongFast";

constexpr size_t kHeaderSize = 16;
constexpr size_t kMaxFrame = 255;
constexpr uint32_t kBroadcast = 0xFFFFFFFF;

// The hash every frame of the default channel carries: its name and its public
// key, xored together.
uint8_t defaultChannelHash();

// AES-128 in counter mode over `data`, in place. Encrypts and decrypts alike.
void cryptDefaultChannel(uint32_t from, uint32_t packetId, uint8_t* data, size_t length);

void aes128EncryptBlock(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);

enum class Kind : uint8_t {
  Invalid,    // too short to be a Meshtastic frame
  Duplicate,  // heard before, usually relayed by another node
  Private,    // another channel or a direct message: not readable here
  Text,
  NodeInfo,
  Other,  // position, telemetry and the rest
};

struct Packet {
  uint32_t to = 0;
  uint32_t from = 0;
  uint32_t id = 0;
  uint8_t hops = 0;  // relays between the sender and here
  std::string text;
  std::string longName;
  std::string shortName;
};

struct Message {
  uint32_t from = 0;
  std::string when;  // "2026-12-29 18:04", local time; empty when no clock is set
  std::string text;
};

struct Node {
  uint32_t num = 0;
  std::string longName;
  std::string shortName;
  int8_t snr = 0;
  uint8_t hops = 0;
  bool heard = false;  // since the app was opened, as against known from the card
  uint32_t heardAtMs = 0;
};

// Only what the reading cuts can draw: Latin-1 stays, typographic punctuation
// becomes its plain form, a run of emoji becomes "(emoji)", line breaks become
// spaces. Broken UTF-8 becomes '?'.
std::string printable(const std::string& utf8, size_t maxBytes);

class Receiver {
 public:
  static constexpr size_t kMaxMessages = 100;
  static constexpr size_t kMaxNodes = 60;

  Kind receive(const uint8_t* frame, size_t length, int8_t snr, uint32_t nowMs, Packet& out);

  void addMessage(Message message);
  const std::vector<Message>& messages() const { return messages_; }
  const std::vector<Node>& nodes() const { return nodes_; }  // most recently heard first
  int heardNodes() const;

  // The sender's long name, or "Node 1a2b" while none has been announced.
  std::string nameOf(uint32_t num) const;

  uint32_t packets() const { return packets_; }
  uint32_t privatePackets() const { return private_; }
  bool namesChanged() const { return namesChanged_; }

  // The card's two files, a line each. A line that does not parse is skipped.
  static std::string messageLine(const Message& message);
  static bool parseMessageLine(const std::string& line, Message& out);
  std::string nodesFile() const;
  void loadNodes(const std::string& file);

 private:
  bool seenBefore(uint32_t from, uint32_t id);
  Node& touchNode(uint32_t num);

  struct Seen {
    uint32_t from;
    uint32_t id;
  };
  static constexpr size_t kSeen = 64;
  Seen seen_[kSeen] = {};
  size_t seenCount_ = 0;
  size_t seenNext_ = 0;

  std::vector<Message> messages_;
  std::vector<Node> nodes_;
  uint32_t packets_ = 0;
  uint32_t private_ = 0;
  bool namesChanged_ = false;
};

}  // namespace mesh
