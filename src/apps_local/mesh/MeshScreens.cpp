#include "MeshScreens.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "../ui/ToyboxText.h"

namespace meshui {
namespace {

constexpr int16_t kFooterHeight = toybox::kPillHeight;
constexpr int16_t kPagerHeight = 56;
constexpr int16_t kNodeRow = 88;
constexpr int kMaxLines = 8;
constexpr int16_t kRowPad = 10;

fui::TextStyle plain(const fui::FontId font, const fui::TextAlign align = fui::TextAlign::Left,
                     const uint8_t maxLines = 1) {
  fui::TextStyle style;
  style.font = font;
  style.align = align;
  style.color = fui::Color::Black;
  style.maxLines = maxLines;
  return style;
}

int16_t widthOf(toybox::Screen& screen, const std::string& text, const fui::TextStyle& style) {
  return screen.target().measureText(style.font, text.c_str(), style).width;
}

// Broken between words; a run of letters wider than the line (a link) is
// broken where it must be, never inside a character.
std::vector<std::string> wrap(toybox::Screen& screen, const std::string& text, const int16_t width,
                              const fui::TextStyle& style) {
  std::vector<std::string> lines;
  std::string line;
  size_t lastSpace = std::string::npos;
  size_t i = 0;
  while (i < text.size()) {
    size_t next = i + 1;
    while (next < text.size() && (static_cast<uint8_t>(text[next]) & 0xC0) == 0x80) ++next;
    const std::string glyph = text.substr(i, next - i);
    i = next;
    if (glyph == " ") lastSpace = line.size();
    line += glyph;
    if (glyph == " " || line.size() == glyph.size() || widthOf(screen, line, style) <= width) continue;
    if (lastSpace != std::string::npos && lastSpace > 0) {
      lines.push_back(line.substr(0, lastSpace));
      line.erase(0, lastSpace + 1);
    } else {
      line.resize(line.size() - glyph.size());
      lines.push_back(line);
      line = glyph;
    }
    lastSpace = std::string::npos;
  }
  if (!line.empty()) lines.push_back(line);
  if (static_cast<int>(lines.size()) > kMaxLines) {
    lines.resize(kMaxLines);
    lines.back() += " ...";
  }
  return lines;
}

void rule(toybox::Screen& screen, const int16_t y) {
  const fui::DeviceContext& device = screen.device();
  screen.target().fill(
      fui::makeRect(toybox::kMargin, y, static_cast<int16_t>(device.width - 2 * toybox::kMargin), toybox::kHairline),
      fui::Paint::solid(fui::Color::Black));
}

void button(toybox::Screen& screen, const fui::Rect& box, const char* label, const fui::ActionId action,
            const bool filled) {
  fui::ButtonProps props;
  props.label = label;
  props.action = action;
  props.text = toybox::buttonText(screen.theme());
  if (!filled) props.styles = toybox::rowStyles();
  screen.button(props, box);
}

fui::Rect half(const fui::Rect& box, const bool right) {
  const int16_t width = static_cast<int16_t>((box.width - toybox::kGutter) / 2);
  return fui::makeRect(right ? static_cast<int16_t>(box.x + box.width - width) : box.x, box.y, width, box.height);
}

// Everything around the list: band, what the radio is doing, the two tabs.
// Returns the list's box.
fui::Rect chrome(toybox::Screen& screen, const Model& model, const bool nodes) {
  fui::HeaderProps header;
  header.title = "MESH";
  header.borderEdges = fui::EdgesNone;
  toybox::headerBand(screen, header);

  const fui::DeviceContext& device = screen.device();
  const int16_t width = static_cast<int16_t>(device.width - 2 * toybox::kMargin);
  const fui::TextStyle small = plain(toybox::kSmallFont);
  const int16_t line = screen.target().lineHeight(small.font);
  int16_t y = static_cast<int16_t>(toybox::kBodyTop - toybox::kGutter);
  for (const char* text : {model.status, model.tally, model.noise, model.signals}) {
    if (text[0] == '\0') continue;
    screen.target().text(fui::makeRect(toybox::kMargin, y, width, line), text, small);
    y = static_cast<int16_t>(y + line);
  }
  y = static_cast<int16_t>(y + kRowPad);
  rule(screen, y);

  const fui::Rect footer = fui::makeRect(
      toybox::kMargin, static_cast<int16_t>(device.height - toybox::kMargin - kFooterHeight), width, kFooterHeight);
  button(screen, half(footer, false), "MESSAGES", ActionMessages, !nodes);
  button(screen, half(footer, true), "NODES", ActionNodes, nodes);
  return fui::makeRect(toybox::kMargin, static_cast<int16_t>(y + toybox::kHairline), width,
                       static_cast<int16_t>(footer.y - toybox::kGutter - y - toybox::kHairline));
}

void pager(toybox::Screen& screen, const fui::Rect& list, const Page& page, const char* back, const char* forward) {
  const fui::Rect row =
      fui::makeRect(list.x, static_cast<int16_t>(list.y + list.height - kPagerHeight), list.width, kPagerHeight);
  if (page.older) button(screen, half(row, false), back, ActionOlder, false);
  if (page.newer) button(screen, half(row, true), forward, ActionNewer, false);
}

void notice(toybox::Screen& screen, const fui::Rect& list, const char* text, const bool retry) {
  const fui::TextStyle style = plain(toybox::kBodyFont, fui::TextAlign::Center);
  const int16_t line = screen.target().lineHeight(style.font);
  const std::vector<std::string> lines =
      wrap(screen, text, static_cast<int16_t>(list.width - 2 * toybox::kMargin), style);
  int16_t y = static_cast<int16_t>(list.y + (list.height - line * static_cast<int>(lines.size())) / 3);
  for (const std::string& each : lines) {
    screen.target().text(fui::makeRect(list.x, y, list.width, line), each.c_str(), style);
    y = static_cast<int16_t>(y + line);
  }
  if (retry) {
    const int16_t width = static_cast<int16_t>(list.width / 2);
    button(screen,
           fui::makeRect(static_cast<int16_t>(list.x + (list.width - width) / 2),
                         static_cast<int16_t>(y + toybox::kGutter * 2), width, kFooterHeight),
           "TRY AGAIN", ActionRetry, true);
  }
}

// "18:04" today, "28.12. 18:04" before.
std::string shortTime(const std::string& when, const char* today) {
  if (when.size() != 16) return std::string();
  if (when.compare(0, 10, today) == 0) return when.substr(11);
  return when.substr(8, 2) + "." + when.substr(5, 2) + ". " + when.substr(11);
}

// A name on the left and a short word on the right of one line. The name gives
// way, because the right side is always short.
void nameLine(toybox::Screen& screen, const fui::Rect& row, const std::string& name, const std::string& right) {
  const fui::TextStyle nameStyle = plain(kNameFont);
  const fui::TextStyle rightStyle = plain(toybox::kSmallFont, fui::TextAlign::Right);
  const int16_t rightWidth = right.empty() ? 0 : static_cast<int16_t>(widthOf(screen, right, rightStyle) + 4);
  const int16_t nameWidth = static_cast<int16_t>(row.width - rightWidth - toybox::kGutter);
  const std::string drawn = toybox::fitLines(screen.target(), name.c_str(), nameWidth, 1, nameStyle);
  screen.target().text(fui::makeRect(row.x, row.y, nameWidth, row.height), drawn.c_str(), nameStyle);
  if (rightWidth > 0) {
    screen.target().text(
        fui::makeRect(static_cast<int16_t>(row.x + row.width - rightWidth), row.y, rightWidth, row.height),
        right.c_str(), rightStyle);
  }
}

std::string ago(const uint32_t elapsedMs) {
  const unsigned minutes = static_cast<unsigned>(elapsedMs / 60000U);
  if (minutes == 0) return "just now";
  char text[24];
  if (minutes < 60) {
    std::snprintf(text, sizeof(text), "%u min ago", minutes);
  } else {
    std::snprintf(text, sizeof(text), "%u h ago", minutes / 60);
  }
  return text;
}

}  // namespace

Page buildMessages(toybox::Screen& screen, const Model& model) {
  Page page;
  fui::Rect list = chrome(screen, model, false);
  const std::vector<mesh::Message>& messages = model.receiver->messages();
  if (model.problem != nullptr && messages.empty()) {
    notice(screen, list, model.problem, true);
    return page;
  }
  if (messages.empty()) {
    notice(screen, list,
           model.receiver->packets() > 0
               ? "The radio hears other devices, but nobody has written in the public channel yet."
               : "Nothing heard yet. Keep this screen open, best near a window. New messages appear by themselves.",
           false);
    return page;
  }

  const fui::TextStyle body = plain(toybox::kBodyFont);
  const int16_t nameHeight = screen.target().lineHeight(kNameFont);
  const int16_t lineHeight = screen.target().lineHeight(body.font);
  const int end = static_cast<int>(messages.size()) - model.skip;

  // Fills the box from the newest upwards, first without room for the pager
  // and again with it if there is something to page to.
  std::vector<std::vector<std::string>> texts;
  int first = end;
  const auto fill = [&](const int16_t room) {
    texts.clear();
    first = end;
    int used = 0;
    while (first > 0) {
      std::vector<std::string> lines = wrap(screen, messages[static_cast<size_t>(first - 1)].text, list.width, body);
      const int height = nameHeight + lineHeight * static_cast<int>(lines.size()) + 2 * kRowPad;
      if (used + height > room && first != end) break;
      used += height;
      texts.push_back(std::move(lines));
      --first;
    }
  };
  fill(list.height);
  if (first > 0 || model.skip > 0) fill(static_cast<int16_t>(list.height - kPagerHeight - kRowPad));
  page.shown = end - first;
  page.older = first > 0;
  page.newer = model.skip > 0;

  int16_t y = list.y;
  for (int i = first; i < end; ++i) {
    const mesh::Message& message = messages[static_cast<size_t>(i)];
    y = static_cast<int16_t>(y + kRowPad);
    nameLine(screen, fui::makeRect(list.x, y, list.width, nameHeight), model.receiver->nameOf(message.from),
             shortTime(message.when, model.today));
    y = static_cast<int16_t>(y + nameHeight);
    for (const std::string& line : texts[static_cast<size_t>(end - 1 - i)]) {
      screen.target().text(fui::makeRect(list.x, y, list.width, lineHeight), line.c_str(), body);
      y = static_cast<int16_t>(y + lineHeight);
    }
    y = static_cast<int16_t>(y + kRowPad);
    if (i + 1 < end) rule(screen, y);
  }
  pager(screen, list, page, "OLDER", "NEWER");
  return page;
}

Page buildNodes(toybox::Screen& screen, const Model& model) {
  Page page;
  const fui::Rect list = chrome(screen, model, true);
  const std::vector<mesh::Node>& nodes = model.receiver->nodes();
  const int count = static_cast<int>(nodes.size());
  if (count == 0) {
    notice(screen, list,
           model.problem != nullptr ? model.problem
                                    : "No other device heard yet. Most announce themselves every few minutes to hours.",
           model.problem != nullptr);
    return page;
  }

  int rows = list.height / kNodeRow;
  if (count > rows) rows = (list.height - kPagerHeight - kRowPad) / kNodeRow;
  const int first = model.skip;
  const int end = first + rows < count ? first + rows : count;
  page.shown = end - first;
  page.newer = first > 0;
  page.older = end < count;

  const fui::TextStyle small = plain(toybox::kSmallFont);
  const int16_t nameHeight = screen.target().lineHeight(kNameFont);
  const int16_t smallHeight = screen.target().lineHeight(small.font);
  for (int i = first; i < end; ++i) {
    const mesh::Node& node = nodes[static_cast<size_t>(i)];
    int16_t y = static_cast<int16_t>(list.y + (i - first) * kNodeRow + (kNodeRow - nameHeight - smallHeight) / 2);
    std::string route;
    std::string detail = "Known from earlier, not heard yet";
    if (node.heard) {
      char text[48];
      if (node.hops > 0) {
        std::snprintf(text, sizeof(text), node.hops == 1 ? "%u hop" : "%u hops", static_cast<unsigned>(node.hops));
        route = text;
      } else {
        route = "direct";
      }
      // The signal of a relayed packet is the relay's, not this node's.
      const char* signal = node.hops > 0     ? "Relayed"
                           : node.snr >= 0   ? "Strong signal"
                           : node.snr >= -10 ? "Fair signal"
                                             : "Weak signal";
      std::snprintf(text, sizeof(text), "%s, %s", signal, ago(model.nowMs - node.heardAtMs).c_str());
      detail = text;
    }
    nameLine(screen, fui::makeRect(list.x, y, list.width, nameHeight), model.receiver->nameOf(node.num), route);
    y = static_cast<int16_t>(y + nameHeight);
    screen.target().text(fui::makeRect(list.x, y, list.width, smallHeight), detail.c_str(), small);
    if (i + 1 < end) rule(screen, static_cast<int16_t>(list.y + (i - first + 1) * kNodeRow - toybox::kHairline));
  }
  pager(screen, list, page, "MORE", "BACK");
  return page;
}

}  // namespace meshui
