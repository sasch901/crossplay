#pragma once
#include <ctime>

#include "activities/UiListActivity.h"

// Clock configuration under System settings: timezone, 12/24-hour format,
// home-header display, setting time and date by hand, and manual NTP sync. Only reachable when
// halClock.isAvailable() — SettingsActivity gates the entry.
class ClockSettingsActivity final : public UiListActivity {
 public:
  explicit ClockSettingsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  static constexpr int ITEM_COUNT = 7;

  void onEnter() override;

 private:
  int listCount() const override { return ITEM_COUNT; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  const char* headerTitle() const override;

  // Setting by hand: one dialog per field of pending_, saved after the last.
  enum class Field : uint8_t { Hour, Minute, Day, Month, Year };
  void startSetting(Field first);
  void askField(Field field);
  void saveSetting();
  struct tm pending_ = {};

  // Row values are flash/translation strings assigned directly into rowItems_;
  // the formatted values (the live time and date) live here so their
  // pointers stay valid across the frame. Fits "HH:MM PM" + NUL.
  char syncTime_[9] = {0};
  char date_[11] = {0};  // YYYY-MM-DD
  freeink::ui::ListItem rowItems_[ITEM_COUNT]{};
};
