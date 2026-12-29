#pragma once

// The Mesh screens: a model in, a drawn frame out. No renderer, no Activity.
//
// Text from the air is set in the reading cuts, which carry umlauts; the
// device's own words stay in Jersey, which does not.

#include <cstdint>
#include <vector>

#include "../ui/ToyboxScreen.h"
#include "MeshCore.h"

namespace meshui {

namespace fui = freeink::ui;

// The bold reading cut for senders' names; the Activity binds it.
constexpr fui::FontId kNameFont = 3;

enum : fui::ActionId {
  ActionMessages = 380,
  ActionNodes = 381,
  ActionOlder = 382,
  ActionNewer = 383,
  ActionRetry = 384,
};

struct Model {
  const mesh::Receiver* receiver = nullptr;
  const char* status = "";        // "Listening on LongFast, 869.525 MHz"
  const char* tally = "";         // "24 packets from 5 nodes"
  const char* noise = "";         // "Noise -109 dBm, range -112 to -97"; blank until measured
  const char* signals = "";       // "Signals 5, matching 2, damaged 1"
  const char* problem = nullptr;  // set when the radio is not listening
  const char* today = "";         // "2026-12-29", to leave the date off today's times
  uint32_t nowMs = 0;
  int skip = 0;  // rows between the newest and the last one drawn
};

struct Page {
  int shown = 0;
  bool older = false;
  bool newer = false;
};

// Both return what they drew, so paging steps by exactly one page.
Page buildMessages(toybox::Screen& screen, const Model& model);
Page buildNodes(toybox::Screen& screen, const Model& model);

}  // namespace meshui
