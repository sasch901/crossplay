#include "MeshCore.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace mesh {
namespace {

// Meshtastic's published default key ("AQ=="), the one every device ships with.
constexpr uint8_t kDefaultKey[16] = {0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59,
                                     0xf0, 0xbc, 0xff, 0xab, 0xcf, 0x4e, 0x69, 0x01};

constexpr uint32_t kPortText = 1;
constexpr uint32_t kPortNodeInfo = 4;

constexpr size_t kMaxText = 240;
constexpr size_t kMaxLongName = 40;
constexpr size_t kMaxShortName = 8;

constexpr uint8_t kSbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76, 0xca, 0x82, 0xc9,
    0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0, 0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f,
    0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15, 0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07,
    0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75, 0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3,
    0x29, 0xe3, 0x2f, 0x84, 0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58,
    0xcf, 0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8, 0x51, 0xa3,
    0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2, 0xcd, 0x0c, 0x13, 0xec, 0x5f,
    0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73, 0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88,
    0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb, 0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac,
    0x62, 0x91, 0x95, 0xe4, 0x79, 0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a,
    0xae, 0x08, 0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a, 0x70,
    0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e, 0xe1, 0xf8, 0x98, 0x11,
    0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf, 0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42,
    0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16};

uint8_t doubled(const uint8_t x) { return static_cast<uint8_t>((x << 1) ^ ((x & 0x80) != 0 ? 0x1b : 0)); }

uint32_t readLe32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 |
         static_cast<uint32_t>(p[3]) << 24;
}

void writeLe32(uint8_t* p, const uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}

// One protobuf field at a time. Everything comes off the air, so each length
// is checked against what is left.
class Fields {
 public:
  Fields(const uint8_t* data, const size_t length) : p_(data), end_(data + length) {}

  bool next() {
    uint64_t tag = 0;
    if (p_ == end_ || !varint(tag)) return false;
    number = static_cast<uint32_t>(tag >> 3);
    bytes = nullptr;
    length = 0;
    value = 0;
    switch (tag & 7) {
      case 0:
        return varint(value);
      case 1:
        return skip(8);
      case 2: {
        uint64_t n = 0;
        if (!varint(n) || n > static_cast<uint64_t>(end_ - p_)) return fail();
        bytes = p_;
        length = static_cast<size_t>(n);
        p_ += length;
        return true;
      }
      case 5:
        return skip(4);
      default:
        return fail();
    }
  }
  // Distinguishes "read to the end" from "stopped at something malformed",
  // which is how a frame decrypted with the wrong key is told from a right one.
  bool clean() const { return !failed_ && p_ == end_; }

  uint32_t number = 0;
  uint64_t value = 0;
  const uint8_t* bytes = nullptr;
  size_t length = 0;

 private:
  bool fail() {
    failed_ = true;
    return false;
  }
  bool skip(const size_t n) {
    if (static_cast<size_t>(end_ - p_) < n) return fail();
    p_ += n;
    return true;
  }
  bool varint(uint64_t& out) {
    out = 0;
    for (int shift = 0; shift < 64 && p_ != end_; shift += 7) {
      const uint8_t byte = *p_++;
      out |= static_cast<uint64_t>(byte & 0x7F) << shift;
      if ((byte & 0x80) == 0) return true;
    }
    return fail();
  }

  const uint8_t* p_;
  const uint8_t* end_;
  bool failed_ = false;
};

std::string toString(const Fields& field) {
  return field.bytes == nullptr ? std::string() : std::string(reinterpret_cast<const char*>(field.bytes), field.length);
}

// The next code point, or 0xFFFD for a byte that is not valid UTF-8.
uint32_t nextCodePoint(const std::string& s, size_t& i) {
  const uint8_t lead = static_cast<uint8_t>(s[i++]);
  if (lead < 0x80) return lead;
  const int more = lead >= 0xF0 && lead < 0xF8   ? 3
                   : lead >= 0xE0 && lead < 0xF0 ? 2
                   : lead >= 0xC2 && lead < 0xE0 ? 1
                                                 : 0;
  if (more == 0) return 0xFFFD;
  uint32_t cp = lead & (0x3F >> more);
  for (int k = 0; k < more; ++k) {
    if (i >= s.size() || (static_cast<uint8_t>(s[i]) & 0xC0) != 0x80) return 0xFFFD;
    cp = cp << 6 | (static_cast<uint8_t>(s[i++]) & 0x3F);
  }
  return cp;
}

const char* plainForm(const uint32_t cp) {
  switch (cp) {
    case 0x2018:
    case 0x2019:
    case 0x201A:
      return "'";
    case 0x201C:
    case 0x201D:
    case 0x201E:
      return "\"";
    case 0x2010:
    case 0x2011:
    case 0x2012:
    case 0x2013:
    case 0x2014:
      return "-";
    case 0x2026:
      return "...";
    case 0x20AC:
      return "EUR";
    case 0x1E9E:
      return "SS";
    default:
      return nullptr;
  }
}

bool isEmoji(const uint32_t cp) { return cp >= 0x1F000 || (cp >= 0x2190 && cp <= 0x2BFF); }

bool invisible(const uint32_t cp) {
  return cp == 0x200B || cp == 0x200D || cp == 0x2060 || cp == 0xFEFF || (cp >= 0xFE00 && cp <= 0xFE0F);
}

}  // namespace

void aes128EncryptBlock(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]) {
  uint8_t round[16];
  uint8_t s[16];
  std::memcpy(round, key, 16);
  for (int i = 0; i < 16; ++i) s[i] = in[i] ^ round[i];

  uint8_t rcon = 1;
  for (int r = 1; r <= 10; ++r) {
    round[0] ^= static_cast<uint8_t>(kSbox[round[13]] ^ rcon);
    round[1] ^= kSbox[round[14]];
    round[2] ^= kSbox[round[15]];
    round[3] ^= kSbox[round[12]];
    for (int i = 4; i < 16; ++i) round[i] ^= round[i - 4];
    rcon = doubled(rcon);

    uint8_t t[16];
    for (int c = 0; c < 4; ++c) {
      for (int row = 0; row < 4; ++row) t[c * 4 + row] = kSbox[s[((c + row) % 4) * 4 + row]];
    }
    for (int c = 0; c < 4; ++c) {
      uint8_t* col = t + c * 4;
      if (r != 10) {
        const uint8_t all = col[0] ^ col[1] ^ col[2] ^ col[3];
        const uint8_t first = col[0];
        for (int row = 0; row < 4; ++row) {
          const uint8_t below = row == 3 ? first : col[row + 1];
          col[row] ^= static_cast<uint8_t>(all ^ doubled(static_cast<uint8_t>(col[row] ^ below)));
        }
      }
      for (int row = 0; row < 4; ++row) s[c * 4 + row] = col[row] ^ round[c * 4 + row];
    }
  }
  std::memcpy(out, s, 16);
}

uint8_t defaultChannelHash() {
  uint8_t hash = 0;
  for (const char* c = kChannelName; *c != '\0'; ++c) hash ^= static_cast<uint8_t>(*c);
  for (const uint8_t byte : kDefaultKey) hash ^= byte;
  return hash;
}

void cryptDefaultChannel(const uint32_t from, const uint32_t packetId, uint8_t* data, const size_t length) {
  uint8_t counter[16] = {};
  writeLe32(counter, packetId);
  writeLe32(counter + 8, from);
  uint8_t stream[16];
  for (size_t i = 0; i < length; ++i) {
    if (i % 16 == 0) {
      aes128EncryptBlock(kDefaultKey, counter, stream);
      // A frame is at most 16 blocks, so the count never leaves the last byte.
      ++counter[15];
    }
    data[i] ^= stream[i % 16];
  }
}

std::string printable(const std::string& utf8, const size_t maxBytes) {
  std::string out;
  bool lastWasEmoji = false;
  size_t i = 0;
  while (i < utf8.size()) {
    const uint32_t cp = nextCodePoint(utf8, i);
    if (invisible(cp)) continue;
    std::string piece;
    if (isEmoji(cp)) {
      if (lastWasEmoji) continue;
      piece = "(emoji)";
    } else if (cp < 0x20 || cp == 0x7F || cp == 0xA0) {
      if (out.empty() || out.back() == ' ') continue;
      piece = " ";
    } else if (cp < 0x7F) {
      piece = static_cast<char>(cp);
    } else if (cp > 0xA0 && cp <= 0xFF) {
      piece = {static_cast<char>(0xC0 | cp >> 6), static_cast<char>(0x80 | (cp & 0x3F))};
    } else {
      const char* plain = plainForm(cp);
      piece = plain != nullptr ? plain : "?";
    }
    if (out.size() + piece.size() > maxBytes) break;
    lastWasEmoji = isEmoji(cp);
    out += piece;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

bool Receiver::seenBefore(const uint32_t from, const uint32_t id) {
  for (size_t i = 0; i < seenCount_; ++i) {
    if (seen_[i].from == from && seen_[i].id == id) return true;
  }
  seen_[seenNext_] = {from, id};
  seenNext_ = (seenNext_ + 1) % kSeen;
  if (seenCount_ < kSeen) ++seenCount_;
  return false;
}

Node& Receiver::touchNode(const uint32_t num) {
  const auto found = std::find_if(nodes_.begin(), nodes_.end(), [num](const Node& n) { return n.num == num; });
  if (found != nodes_.end()) {
    std::rotate(nodes_.begin(), found, found + 1);
  } else {
    if (nodes_.size() >= kMaxNodes) nodes_.pop_back();
    Node node;
    node.num = num;
    nodes_.insert(nodes_.begin(), std::move(node));
  }
  return nodes_.front();
}

Kind Receiver::receive(const uint8_t* frame, const size_t length, const int8_t snr, const uint32_t nowMs, Packet& out) {
  out = Packet{};
  if (frame == nullptr || length < kHeaderSize || length > kMaxFrame) return Kind::Invalid;
  out.to = readLe32(frame);
  out.from = readLe32(frame + 4);
  out.id = readLe32(frame + 8);
  if (out.from == 0 || out.from == kBroadcast) return Kind::Invalid;
  const uint8_t flags = frame[12];
  const uint8_t hopLimit = flags & 0x07;
  const uint8_t hopStart = flags >> 5;
  out.hops = hopStart > hopLimit ? static_cast<uint8_t>(hopStart - hopLimit) : 0;

  ++packets_;
  if (seenBefore(out.from, out.id)) return Kind::Duplicate;

  Node& node = touchNode(out.from);
  node.snr = snr;
  node.hops = out.hops;
  node.heard = true;
  node.heardAtMs = nowMs;

  if (frame[13] != defaultChannelHash()) {
    ++private_;
    return Kind::Private;
  }

  uint8_t plain[kMaxFrame];
  const size_t plainLength = length - kHeaderSize;
  std::memcpy(plain, frame + kHeaderSize, plainLength);
  cryptDefaultChannel(out.from, out.id, plain, plainLength);

  uint32_t port = 0;
  const uint8_t* payload = nullptr;
  size_t payloadLength = 0;
  Fields data(plain, plainLength);
  while (data.next()) {
    if (data.number == 1) port = static_cast<uint32_t>(data.value);
    if (data.number == 2 && data.bytes != nullptr) {
      payload = data.bytes;
      payloadLength = data.length;
    }
  }
  // The hash is one byte, so another channel can share it. Its frames decrypt
  // to noise, which does not parse.
  if (!data.clean() || port == 0) {
    ++private_;
    return Kind::Private;
  }

  if (port == kPortText && payload != nullptr) {
    out.text = printable(std::string(reinterpret_cast<const char*>(payload), payloadLength), kMaxText);
    return out.text.empty() ? Kind::Other : Kind::Text;
  }
  if (port == kPortNodeInfo && payload != nullptr) {
    Fields user(payload, payloadLength);
    while (user.next()) {
      if (user.number == 2) out.longName = printable(toString(user), kMaxLongName);
      if (user.number == 3) out.shortName = printable(toString(user), kMaxShortName);
    }
    if (!user.clean()) return Kind::Other;
    if (!out.longName.empty() && (node.longName != out.longName || node.shortName != out.shortName)) {
      node.longName = out.longName;
      node.shortName = out.shortName;
      namesChanged_ = true;
    }
    return Kind::NodeInfo;
  }
  return Kind::Other;
}

void Receiver::addMessage(Message message) {
  if (messages_.size() >= kMaxMessages) messages_.erase(messages_.begin());
  messages_.push_back(std::move(message));
}

int Receiver::heardNodes() const {
  return static_cast<int>(std::count_if(nodes_.begin(), nodes_.end(), [](const Node& n) { return n.heard; }));
}

std::string Receiver::nameOf(const uint32_t num) const {
  for (const Node& node : nodes_) {
    if (node.num == num && !node.longName.empty()) return node.longName;
  }
  char fallback[16];
  std::snprintf(fallback, sizeof(fallback), "Node %04x", static_cast<unsigned>(num & 0xFFFF));
  return fallback;
}

std::string Receiver::messageLine(const Message& message) {
  char from[12];
  std::snprintf(from, sizeof(from), "%08x", static_cast<unsigned>(message.from));
  return message.when + "\t" + from + "\t" + message.text + "\n";
}

bool Receiver::parseMessageLine(const std::string& line, Message& out) {
  const size_t first = line.find('\t');
  const size_t second = first == std::string::npos ? std::string::npos : line.find('\t', first + 1);
  if (second == std::string::npos) return false;
  out.when = line.substr(0, first);
  out.from = static_cast<uint32_t>(std::strtoul(line.substr(first + 1, second - first - 1).c_str(), nullptr, 16));
  out.text = printable(line.substr(second + 1), kMaxText);
  return out.from != 0 && !out.text.empty() && (out.when.empty() || out.when.size() == 16);
}

std::string Receiver::nodesFile() const {
  std::string file;
  for (const Node& node : nodes_) {
    if (node.longName.empty()) continue;
    char num[12];
    std::snprintf(num, sizeof(num), "%08x", static_cast<unsigned>(node.num));
    file += std::string(num) + "\t" + node.shortName + "\t" + node.longName + "\n";
  }
  return file;
}

void Receiver::loadNodes(const std::string& file) {
  size_t start = 0;
  while (start < file.size() && nodes_.size() < kMaxNodes) {
    size_t end = file.find('\n', start);
    if (end == std::string::npos) end = file.size();
    const std::string line = file.substr(start, end - start);
    start = end + 1;
    const size_t first = line.find('\t');
    const size_t second = first == std::string::npos ? std::string::npos : line.find('\t', first + 1);
    if (second == std::string::npos) continue;
    Node node;
    node.num = static_cast<uint32_t>(std::strtoul(line.substr(0, first).c_str(), nullptr, 16));
    node.shortName = printable(line.substr(first + 1, second - first - 1), kMaxShortName);
    node.longName = printable(line.substr(second + 1), kMaxLongName);
    if (node.num != 0 && !node.longName.empty()) nodes_.push_back(std::move(node));
  }
}

}  // namespace mesh
