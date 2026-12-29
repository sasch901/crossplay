// The Meshtastic receiver against frames built by an independent AES
// (Python's cryptography package), the FIPS-197 vector, and damaged input.
#include <cstdio>
#include <cstring>
#include <random>

#include "MeshCore.h"

namespace {
int checks = 0;
int failed = 0;
void check(const bool ok, const char* what) {
  ++checks;
  if (!ok) ++failed, std::printf("FAIL mesh  %s\n", what);
}

const uint8_t kText[] = {0xff, 0xff, 0xff, 0xff, 0xb2, 0xa1, 0x5a, 0x7c, 0xcd, 0xab, 0x34, 0x12, 0x63, 0x08, 0x00,
                         0x7d, 0xaa, 0x77, 0x2a, 0xd0, 0xdb, 0xd7, 0xfe, 0xe0, 0x09, 0x97, 0xc5, 0xf0, 0xed, 0x1e,
                         0x15, 0xfd, 0xeb, 0xe9, 0x20, 0x00, 0x9f, 0x04, 0x0e, 0x0b, 0x55, 0xba, 0xb1, 0x87, 0xe5,
                         0xe6, 0x9f, 0xdd, 0x14, 0xd0, 0xc1, 0x4e, 0x7d, 0xcc, 0xbc, 0x37, 0x24, 0xab, 0x8b, 0xf0,
                         0xa4, 0x55, 0xe4, 0xf7, 0x42, 0xe1, 0x4d, 0x6e, 0xe9, 0x72, 0x34};
const uint8_t kNode[] = {0xff, 0xff, 0xff, 0xff, 0xb2, 0xa1, 0x5a, 0x7c, 0x55, 0x00, 0x00, 0x00, 0x63, 0x08, 0x00,
                         0x7d, 0xce, 0x39, 0xcb, 0x9b, 0x50, 0x23, 0x94, 0x34, 0xc0, 0x83, 0x06, 0x0c, 0xa2, 0x24,
                         0xc8, 0x9d, 0x6c, 0xd3, 0x6c, 0x77, 0x67, 0x76, 0xfc, 0x92, 0x56, 0x85, 0x60, 0x68, 0xaa,
                         0x26, 0x4e, 0x91, 0x8a, 0xc2, 0x64, 0xa0, 0x6a, 0xee, 0xd0, 0xe7, 0xf3};
const uint8_t kPosition[] = {0xff, 0xff, 0xff, 0xff, 0x04, 0x03, 0x02, 0x01, 0x99, 0x00, 0x00, 0x00, 0x65,
                             0x08, 0x00, 0x7d, 0xcc, 0x36, 0x5b, 0x42, 0xef, 0xbb, 0x57, 0xb8, 0x7f};
}  // namespace

int main() {
  using namespace mesh;
  {
    uint8_t key[16], in[16], out[16];
    for (int i = 0; i < 16; ++i) key[i] = static_cast<uint8_t>(i), in[i] = static_cast<uint8_t>(i * 0x11);
    const uint8_t want[16] = {0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30,
                              0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a};
    aes128EncryptBlock(key, in, out);
    check(std::memcmp(out, want, 16) == 0, "AES-128 matches FIPS-197");
  }
  check(defaultChannelHash() == 0x08, "the default channel's hash is 8");

  Receiver rx;
  Packet p;
  check(rx.receive(kText, sizeof(kText), 6, 1000, p) == Kind::Text, "a text is a text");
  check(p.text ==
            "Gr\xc3\xbc\xc3\x9f"
            "e aus K\xc3\xb6ln, h\xc3\xb6rt mich jemand? (emoji) 73",
        "umlauts stay, emoji are named");
  check(p.from == 0x7c5aa1b2 && p.to == kBroadcast && p.id == 0x1234abcd, "header fields");
  check(p.hops == 0, "hop start 3, limit 3: heard directly");
  check(rx.nameOf(p.from) == "Node a1b2", "an unnamed node gets its number");
  check(rx.receive(kText, sizeof(kText), 6, 1100, p) == Kind::Duplicate, "a relayed copy is not shown twice");
  check(!rx.namesChanged(), "no names learnt yet");
  check(rx.receive(kNode, sizeof(kNode), 5, 1200, p) == Kind::NodeInfo, "node info is recognised");
  check(rx.nameOf(0x7c5aa1b2) == "K\xc3\xb6ln Dachstation" && rx.namesChanged(), "and names the node");
  check(rx.receive(kPosition, sizeof(kPosition), -12, 1300, p) == Kind::Other, "a position is counted only");
  check(rx.nodes().size() == 2 && rx.nodes()[0].num == 0x01020304 && rx.nodes()[0].snr == -12, "newest node first");
  check(rx.packets() == 4 && rx.privatePackets() == 0, "counters");

  uint8_t other[sizeof(kText)];
  std::memcpy(other, kText, sizeof(other));
  other[8] ^= 1;
  other[13] = 0x77;
  check(rx.receive(other, sizeof(other), 0, 0, p) == Kind::Private && p.text.empty(), "another channel is private");
  other[8] ^= 2;
  other[13] = 0x08;
  check(rx.receive(other, sizeof(other), 0, 0, p) == Kind::Private, "a wrong decryption is noise, not text");
  check(rx.receive(kText, 15, 0, 0, p) == Kind::Invalid, "a short frame is refused");

  std::mt19937 random(1);
  for (int i = 0; i < 200000; ++i) {
    uint8_t frame[kMaxFrame];
    const size_t n = random() % (kMaxFrame + 1);
    for (size_t k = 0; k < n; ++k) frame[k] = static_cast<uint8_t>(random());
    if (n > 13) frame[13] = 0x08;
    rx.receive(frame, n, 0, 0, p);
    if (p.text.size() > 240 || rx.nodes().size() > Receiver::kMaxNodes) return std::puts("FAIL mesh  bounds"), 1;
  }

  Message m;
  m.when = "2026-12-29 18:04";
  m.from = 0x7c5aa1b2;
  m.text = "Hallo";
  Message back;
  std::string line = Receiver::messageLine(m);
  line.pop_back();
  check(Receiver::parseMessageLine(line, back) && back.when == m.when && back.from == m.from && back.text == m.text,
        "a message survives the card");
  check(!Receiver::parseMessageLine("half a li", back), "a torn line is skipped");
  Receiver other2;
  other2.loadNodes("7c5aa1b2\tKD1\tDach\nrubbish\n00000000\tx\ty\n");
  check(other2.nodes().size() == 1 && other2.nameOf(0x7c5aa1b2) == "Dach" && other2.heardNodes() == 0, "names load");
  check(other2.nodesFile() == "7c5aa1b2\tKD1\tDach\n", "and write back the same");
  for (int i = 0; i < 150; ++i) other2.addMessage(m);
  check(other2.messages().size() == Receiver::kMaxMessages, "the message list is bounded");
  check(printable("a\nb\r\n\tc \xff\xe2\x80\x9e", 99) == "a b c ?\"", "line breaks, broken bytes, quotes");

  std::printf("mesh: %d checks, %d failed\n", checks, failed);
  return failed != 0;
}
