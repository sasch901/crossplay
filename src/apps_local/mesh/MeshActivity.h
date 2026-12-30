#pragma once

// Mesh: reads the public Meshtastic channel over the board's LoRa radio.
//
// MeshCore holds the protocol, MeshScreens the layout. This file keeps the
// radio, the card and the paging. It never transmits.

// The radio is the LilyGo T5 S3 Pro's. The preview flag puts the app on a
// simulator's shelf with stand-in nodes, to look at the screens.
#if FREEINK_DEVICE_LILYGO || defined(CROSSPLAY_MESH_PREVIEW)
#define CROSSPLAY_HAS_MESH 1
#else
#define CROSSPLAY_HAS_MESH 0
#endif

#if CROSSPLAY_HAS_MESH

#include <cstdint>
#include <memory>
#include <string>

#include "../../activities/Activity.h"
#include "../ui/ToyboxScreen.h"
#include "MeshCore.h"
#include "MeshScreens.h"

class MeshActivity final : public Activity {
 public:
  MeshActivity(GfxRenderer& renderer, MappedInputManager& mappedInput) : Activity("Mesh", renderer, mappedInput) {}

  static std::unique_ptr<Activity> create(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  // The radio only listens while the device is awake.
  bool preventAutoSleep() override { return listening_; }
  bool idlesWhileAwake() override { return true; }

 private:
  void startRadio();
  void pollRadio();
  void readSurvey();
  void loadCard();
  void show(bool nodes, int skip);
  void turnPage(bool older);

  // Guarded by RenderLock where loop() changes it: the render task reads it.
  mesh::Receiver receiver_;
  bool listening_ = false;
  const char* problem_ = nullptr;
  bool showNodes_ = false;
  int skip_ = 0;
  meshui::Page page_;
  bool stale_ = false;
  uint32_t lastPaintMs_ = 0;
  char noise_[64] = "";
  char signals_[80] = "";
  uint32_t signalsSeen_ = 0;
  uint32_t surveyedAtMs_ = 0;
  std::string lastHeard_;

  toybox::Interactions interactions_;
  bool interactionsReady_ = false;
};

#endif  // CROSSPLAY_HAS_MESH
