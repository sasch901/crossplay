#include "ClockSettingsActivity.h"

#include <GfxRenderer.h>
#include <HalClock.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <memory>

#include "ClockSyncActivity.h"
#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "TimezonePickerActivity.h"
#include "activities/util/IntervalSelectionActivity.h"
#include "components/UITheme.h"
#include "util/Timezones.h"

namespace fui = freeink::ui;

namespace {
enum MenuItem {
  ITEM_TIMEZONE = 0,
  ITEM_DST,
  ITEM_FORMAT,
  ITEM_SHOW_ON_HOME,
  ITEM_SET_TIME,
  ITEM_SET_DATE,
  ITEM_SYNC,
};

const StrId menuNames[ClockSettingsActivity::ITEM_COUNT] = {
    StrId::STR_TIMEZONE,       StrId::STR_CLOCK_DST,      StrId::STR_CLOCK_FORMAT,   StrId::STR_CLOCK_IN_HEADER,
    StrId::STR_CLOCK_SET_TIME, StrId::STR_CLOCK_SET_DATE, StrId::STR_CLOCK_SYNC_NOW,
};

const StrId dstNames[CrossPointSettings::CLOCK_DST_MODE_COUNT] = {StrId::STR_CLOCK_DST_AUTO, StrId::STR_STATE_ON,
                                                                  StrId::STR_STATE_OFF};

constexpr int FIRST_YEAR = 2026;
constexpr int LAST_YEAR = 2040;
}  // namespace

ClockSettingsActivity::ClockSettingsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("ClockSettings", renderer, mappedInput) {}

void ClockSettingsActivity::onEnter() {
  UiListActivity::onEnter();
  for (int i = 0; i < ITEM_COUNT; i++) {
    rowItems_[i].label = I18N.get(menuNames[i]);
    rowItems_[i].actionValue = static_cast<int16_t>(i);
  }
}

const char* ClockSettingsActivity::headerTitle() const { return tr(STR_CLOCK); }

void ClockSettingsActivity::activateIndex(const int index) {
  nav.selected = index;
  app.clearTapFlash();
  switch (index) {
    case ITEM_TIMEZONE:
      if (auto activity = makeUniqueNoThrow<TimezonePickerActivity>(renderer, mappedInput)) {
        startActivityForResult(std::move(activity), nullptr);
      } else {
        LOG_ERR("CLKSET", "OOM: TimezonePickerActivity");
      }
      return;
    case ITEM_DST:
      SETTINGS.clockDst = (SETTINGS.clockDst + 1) % CrossPointSettings::CLOCK_DST_MODE_COUNT;
      timezones::applyToClock();
      break;
    case ITEM_FORMAT:
      SETTINGS.clockFormat = (SETTINGS.clockFormat + 1) % 2;
      break;
    case ITEM_SHOW_ON_HOME:
      SETTINGS.clockShowInHeader = (SETTINGS.clockShowInHeader + 1) % 2;
      break;
    case ITEM_SET_TIME:
      startSetting(Field::Hour);
      return;
    case ITEM_SET_DATE:
      startSetting(Field::Day);
      return;
    case ITEM_SYNC:
      if (auto activity = makeUniqueNoThrow<ClockSyncActivity>(renderer, mappedInput)) {
        startActivityForResult(std::move(activity), nullptr);
      } else {
        LOG_ERR("CLKSET", "OOM: ClockSyncActivity");
      }
      return;
    default:
      return;
  }
  SETTINGS.saveToFile();
  requestUpdate();
}

void ClockSettingsActivity::startSetting(const Field first) {
  // A chip that was never set reads back nothing, or a year from before this feature.
  if (!halClock.localTime(pending_) || pending_.tm_year < FIRST_YEAR - 1900) {
    pending_ = {};
    pending_.tm_year = FIRST_YEAR - 1900;
    pending_.tm_mday = 1;
    pending_.tm_hour = 12;
  }
  askField(first);
}

void ClockSettingsActivity::askField(const Field field) {
  struct Range {
    StrId title;
    int value, min, max, largeStep;
  };
  Range r{};
  switch (field) {
    case Field::Hour:
      r = {StrId::STR_CLOCK_HOUR, pending_.tm_hour, 0, 23, 6};
      break;
    case Field::Minute:
      r = {StrId::STR_CLOCK_MINUTE, pending_.tm_min, 0, 59, 10};
      break;
    case Field::Day:
      r = {StrId::STR_CLOCK_DAY, pending_.tm_mday, 1, 31, 5};
      break;
    case Field::Month:
      r = {StrId::STR_CLOCK_MONTH, pending_.tm_mon + 1, 1, 12, 3};
      break;
    case Field::Year:
      r = {StrId::STR_CLOCK_YEAR, pending_.tm_year + 1900, FIRST_YEAR, LAST_YEAR, 1};
      break;
  }
  auto dialog = makeUniqueNoThrow<IntervalSelectionActivity>(renderer, mappedInput, "ClockField", r.title, r.value,
                                                             r.min, r.max, 1, r.largeStep);
  if (!dialog) {
    LOG_ERR("CLKSET", "OOM: IntervalSelectionActivity");
    return;
  }
  startActivityForResult(std::move(dialog), [this, field](const ActivityResult& result) {
    requestUpdate();
    if (result.isCancelled) return;
    const int value = static_cast<int>(std::get<IntervalResult>(result.data).value);
    switch (field) {
      case Field::Hour:
        pending_.tm_hour = value;
        askField(Field::Minute);
        return;
      case Field::Minute:
        pending_.tm_min = value;
        pending_.tm_sec = 0;
        break;
      case Field::Day:
        pending_.tm_mday = value;
        askField(Field::Month);
        return;
      case Field::Month:
        pending_.tm_mon = value - 1;
        askField(Field::Year);
        return;
      case Field::Year: {
        pending_.tm_year = value - 1900;
        // The dialogs took as long as they took: only the date is the user's.
        struct tm now;
        if (halClock.localTime(now)) {
          pending_.tm_hour = now.tm_hour;
          pending_.tm_min = now.tm_min;
          pending_.tm_sec = now.tm_sec;
        }
        break;
      }
    }
    saveSetting();
  });
}

void ClockSettingsActivity::saveSetting() {
  // The 31st of a shorter month is its last day.
  static constexpr uint8_t DAYS[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  const bool leap = pending_.tm_year % 4 == 0;
  const int days = DAYS[pending_.tm_mon] + (pending_.tm_mon == 1 && leap ? 1 : 0);
  if (pending_.tm_mday > days) pending_.tm_mday = days;
  if (!halClock.setLocal(pending_)) {
    LOG_ERR("CLKSET", "clock not set");
    return;
  }
  SETTINGS.clockHasBeenSynced = 1;
  SETTINGS.saveToFile();
}

void ClockSettingsActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  screen.setContentMarginFromScreen(fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight), 0,
                                                static_cast<int16_t>(metrics.buttonHintsHeight), 0});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));

  // Every value is a flash/translation string or the member time buffer, so
  // the render pass allocates nothing.
  rowItems_[ITEM_TIMEZONE].value = timezones::table()[timezones::activeIndex()].name;
  const uint8_t dst = SETTINGS.clockDst < CrossPointSettings::CLOCK_DST_MODE_COUNT ? SETTINGS.clockDst : uint8_t{0};
  rowItems_[ITEM_DST].value = I18N.get(dstNames[dst]);
  rowItems_[ITEM_FORMAT].value = SETTINGS.clockFormat == 1 ? tr(STR_CLOCK_FORMAT_12H) : tr(STR_CLOCK_FORMAT_24H);
  GUI.setCheckboxRow(rowItems_[ITEM_SHOW_ON_HOME], SETTINGS.clockShowInHeader);
  // The rows that set the clock show it: that confirms a change, previews
  // format and zone, and reads "Not Set" until the clock is first set.
  rowItems_[ITEM_SET_TIME].value =
      SETTINGS.clockHasBeenSynced && halClock.formatTime(syncTime_, sizeof(syncTime_), SETTINGS.clockFormat == 1)
          ? syncTime_
          : tr(STR_NOT_SET);
  struct tm now;
  if (SETTINGS.clockHasBeenSynced && halClock.localTime(now)) {
    strftime(date_, sizeof(date_), "%Y-%m-%d", &now);
    rowItems_[ITEM_SET_DATE].value = date_;
  } else {
    rowItems_[ITEM_SET_DATE].value = tr(STR_NOT_SET);
  }

  fui::ListProps props;
  props.items = rowItems_;
  props.count = ITEM_COUNT;
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  props.valueInset = 8;
  props.labelText = screen.theme().smallText;
  props.labelText.maxLines = 2;
  syncListViewport(screen, props);
  screen.list(props);
}
