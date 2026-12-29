#include "MeshActivity.h"

#if CROSSPLAY_HAS_MESH

#include <HalClock.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#ifndef CROSSPLAY_MESH_PREVIEW
#include <HalLora.h>
#endif

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <vector>

#include "../Shelf.h"
#include "../ui/ToyboxFonts.h"
#include "../ui/ToyboxTheme.h"

namespace fui = freeink::ui;

namespace {

constexpr char kDirectory[] = "/mesh";
constexpr char kMessagesPath[] = "/mesh/messages.txt";
constexpr char kNodesPath[] = "/mesh/nodes.txt";
// Read back from the end of a file that only grows: more than kMaxMessages
// ordinary lines.
constexpr size_t kMessagesTail = 16 * 1024;
constexpr size_t kNodesCap = 16 * 1024;

// Counters and times may lag; a message may not. Each paint is a visible blink.
constexpr uint32_t kQuietRepaintMs = 30000;
// The noise level always moves, so it repaints on its own slower beat.
constexpr uint32_t kNoiseRepaintMs = 60000;
constexpr uint32_t kSurveyMs = 1000;

std::string localNow() {
  struct tm now = {};
  if (!halClock.localTime(now) || now.tm_year < 124) return std::string();
  char text[32];
  if (strftime(text, sizeof(text), "%Y-%m-%d %H:%M", &now) == 0) return std::string();
  return text;
}

}  // namespace

std::unique_ptr<Activity> MeshActivity::create(GfxRenderer& renderer, MappedInputManager& mappedInput) {
  return makeUniqueNoThrow<MeshActivity>(renderer, mappedInput);
}

void MeshActivity::onEnter() {
  Activity::onEnter();
  toybox::ensureFonts(renderer);
  loadCard();
  startRadio();
  requestUpdate();
}

void MeshActivity::onExit() {
#ifndef CROSSPLAY_MESH_PREVIEW
  Lora.end();
#endif
  listening_ = false;
  if (receiver_.namesChanged() && Storage.ensureDirectoryExists(kDirectory)) {
    if (!Storage.writeFile(kNodesPath, String(receiver_.nodesFile().c_str()))) {
      LOG_ERR("MESH", "could not save the node names");
    }
  }
  Activity::onExit();
}

void MeshActivity::loadCard() {
  std::string file;
  if (Storage.exists(kNodesPath) && Storage.readFileToString("MESH", kNodesPath, kNodesCap, file)) {
    receiver_.loadNodes(file);
  }
  HalFile messages;
  if (!Storage.exists(kMessagesPath) || !Storage.openFileForRead("MESH", kMessagesPath, messages)) return;
  const size_t size = messages.size();
  const size_t start = size > kMessagesTail ? size - kMessagesTail : 0;
  auto buffer = makeUniqueNoThrow<char[]>(size - start);
  if (!buffer || !messages.seek(start)) {
    LOG_ERR("MESH", "could not read the saved messages");
    return;
  }
  const int got = messages.read(buffer.get(), size - start);
  if (got <= 0) return;
  file.assign(buffer.get(), static_cast<size_t>(got));
  // Starting mid-file means starting mid-line.
  size_t at = 0;
  if (start > 0) {
    const size_t firstEnd = file.find('\n');
    at = firstEnd == std::string::npos ? file.size() : firstEnd + 1;
  }
  while (at < file.size()) {
    size_t end = file.find('\n', at);
    if (end == std::string::npos) end = file.size();
    mesh::Message message;
    if (mesh::Receiver::parseMessageLine(file.substr(at, end - at), message)) receiver_.addMessage(std::move(message));
    at = end + 1;
  }
}

void MeshActivity::startRadio() {
  problem_ = nullptr;
#ifdef CROSSPLAY_MESH_PREVIEW
  listening_ = true;
  std::snprintf(noise_, sizeof(noise_), "Noise -109 dBm, range -113 to -97");
  std::snprintf(signals_, sizeof(signals_), "Signals 5, matching 4, damaged 1");
  // One bare frame per known node, so the node list shows signals and hops.
  const std::vector<mesh::Node> known = receiver_.nodes();
  for (size_t i = 0; i + 1 < known.size(); ++i) {
    uint8_t frame[mesh::kHeaderSize] = {};
    for (int k = 0; k < 4; ++k) frame[4 + k] = static_cast<uint8_t>(known[i].num >> (8 * k));
    frame[8] = 1;
    frame[12] = static_cast<uint8_t>(3U << 5 | (3U - i % 3));
    mesh::Packet packet;
    receiver_.receive(frame, sizeof(frame), static_cast<int8_t>(6 - 5 * static_cast<int>(i)), millis(), packet);
  }
#else
  const HalLora::Config config{mesh::kFrequencyMhz, mesh::kBandwidthKhz, mesh::kSpreadingFactor,
                               mesh::kCodingRate,   mesh::kSyncWord,     mesh::kPreambleLength};
  switch (Lora.begin(config)) {
    case HalLora::Status::Ready:
      listening_ = true;
      break;
    case HalLora::Status::NoRadio:
      problem_ = "No LoRa radio answered. The T5 S3 Pro has one, the Pro Lite does not.";
      break;
    default:
      problem_ = "The LoRa radio did not start.";
      break;
  }
#endif
}

void MeshActivity::pollRadio() {
#ifndef CROSSPLAY_MESH_PREVIEW
  if (!listening_) return;
  uint8_t frame[mesh::kMaxFrame];
  int8_t rssi = 0;
  int8_t snr = 0;
  const size_t length = Lora.receive(frame, sizeof(frame), rssi, snr);
  if (Lora.status() != HalLora::Status::Ready) {
    RenderLock lock;
    listening_ = false;
    problem_ = "The LoRa radio stopped answering.";
    requestUpdate();
  }
  readSurvey();
  if (length == 0) return;

  mesh::Packet packet;
  mesh::Message message;
  mesh::Kind kind = mesh::Kind::Invalid;
  {
    RenderLock lock;
    kind = receiver_.receive(frame, length, snr, millis(), packet);
    if (kind == mesh::Kind::Invalid) return;
    const std::string now = localNow();
    if (!now.empty()) lastHeard_ = now.substr(11);
    if (kind == mesh::Kind::Text) {
      message.from = packet.from;
      message.when = now;
      message.text = packet.text;
      receiver_.addMessage(message);
      // Someone reading an older page keeps that page.
      if (!showNodes_ && skip_ > 0) ++skip_;
    }
    stale_ = true;
  }
  LOG_DBG("MESH", "packet kind %d, %u bytes, rssi %d, snr %d", static_cast<int>(kind), static_cast<unsigned>(length),
          rssi, snr);
  if (kind != mesh::Kind::Text) return;
  requestUpdate();

  HalFile file;
  const std::string line = mesh::Receiver::messageLine(message);
  if (!Storage.ensureDirectoryExists(kDirectory) || !Storage.openFileForAppend("MESH", kMessagesPath, file) ||
      file.write(line.data(), line.size()) != line.size()) {
    LOG_ERR("MESH", "could not save a message");
  }
#endif
}

void MeshActivity::readSurvey() {
#ifndef CROSSPLAY_MESH_PREVIEW
  if (millis() - surveyedAtMs_ < kSurveyMs) return;
  surveyedAtMs_ = millis();
  const HalLora::Survey& survey = Lora.survey();
  if (!survey.measured) return;
  const uint32_t seen = survey.signals + survey.matching + survey.damaged;
  RenderLock lock;
  // The first reading shows at once: it says that the receiver measures.
  if (noise_[0] == '\0') requestUpdate();
  if (seen != signalsSeen_ || millis() - lastPaintMs_ >= kNoiseRepaintMs) stale_ = true;
  signalsSeen_ = seen;
  std::snprintf(noise_, sizeof(noise_), "Noise %d dBm, range %d to %d", survey.noiseDbm, survey.lowestDbm,
                survey.highestDbm);
  std::snprintf(signals_, sizeof(signals_), "Signals %u, matching %u, damaged %u",
                static_cast<unsigned>(survey.signals), static_cast<unsigned>(survey.matching),
                static_cast<unsigned>(survey.damaged));
#endif
}

void MeshActivity::show(const bool nodes, const int skip) {
  {
    RenderLock lock;
    showNodes_ = nodes;
    skip_ = skip;
    interactionsReady_ = false;
  }
  requestUpdate();
}

// "Older" is further from the top of the node list and further back in the
// messages; both count rows away from the newest.
void MeshActivity::turnPage(const bool older) {
  if (older ? !page_.older : !page_.newer) return;
  const int step = std::max(page_.shown, 1);
  show(showNodes_, older ? skip_ + step : std::max(0, skip_ - step));
}

void MeshActivity::loop() {
  pollRadio();

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    shelf::leave(renderer, mappedInput);
    return;
  }
  if (stale_ && millis() - lastPaintMs_ >= kQuietRepaintMs) {
    lastPaintMs_ = millis();
    requestUpdate();
  }

  // Messages run downwards to the newest, nodes downwards to the oldest, so
  // the same finger movement means the opposite step.
  const MappedInputManager::SwipeDir swipe = mappedInput.wasSwipe();
  const bool down =
      swipe == MappedInputManager::SwipeDir::Up || mappedInput.wasReleased(MappedInputManager::Button::Down);
  const bool up =
      swipe == MappedInputManager::SwipeDir::Down || mappedInput.wasReleased(MappedInputManager::Button::Up);
  if (down || up) {
    turnPage(showNodes_ ? down : up);
    return;
  }

  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y) || !interactionsReady_) return;
  fui::InputSnapshot input{};
  input.touchReleased = true;
  input.touchX = static_cast<int16_t>(x);
  input.touchY = static_cast<int16_t>(y);
  switch (interactions_.route(input).action) {
    case meshui::ActionMessages:
      show(false, 0);
      return;
    case meshui::ActionNodes:
      show(true, 0);
      return;
    case meshui::ActionOlder:
      turnPage(true);
      return;
    case meshui::ActionNewer:
      turnPage(false);
      return;
    case meshui::ActionRetry:
      startRadio();
      requestUpdate();
      return;
    default:
      return;
  }
}

void MeshActivity::render(RenderLock&&) {
  renderer.clearScreen();
  toybox::Faces faces = toybox::readingChromeFaces();
  fui::GfxRendererTarget target = toybox::makeTarget(renderer, faces);
  target.setFont(meshui::kNameFont, toybox::kReadingBoldFontId);
  const fui::InputSnapshot noInput{};
  interactionsReady_ = false;
  toybox::Frame frame(target, target.deviceContext(), noInput, interactions_);
  toybox::Screen screen(frame);

  const int heard = receiver_.heardNodes();
  char tally[80];
  if (receiver_.packets() == 0) {
    std::snprintf(tally, sizeof(tally), "Nothing received yet");
  } else {
    std::snprintf(tally, sizeof(tally), "%u packets, %d %s%s%s", static_cast<unsigned>(receiver_.packets()), heard,
                  heard == 1 ? "node" : "nodes", lastHeard_.empty() ? "" : ", last at ", lastHeard_.c_str());
  }
  const std::string today = localNow().substr(0, 10);

  meshui::Model model;
  model.receiver = &receiver_;
  model.status = listening_ ? "Listening: LongFast, 869.525 MHz" : "Radio off";
  model.tally = tally;
  if (listening_) {
    model.noise = noise_;
    model.signals = signals_;
  }
  model.problem = problem_;
  model.today = today.c_str();
  model.nowMs = millis();
  model.skip = skip_;
  page_ = showNodes_ ? meshui::buildNodes(screen, model) : meshui::buildMessages(screen, model);

  stale_ = false;
  lastPaintMs_ = millis();
  interactionsReady_ = true;
  toybox::reportOverflow(interactions_, "Mesh");
  renderer.displayBuffer();
}

#endif  // CROSSPLAY_HAS_MESH
