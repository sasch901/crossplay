#include "PowerProbe.h"

#include <BatteryMonitor.h>
#include <HalStorage.h>
#include <Logging.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace powerprobe {
namespace {

constexpr const char* kMark = "/.crosspoint/powerprobe.mark";
constexpr const char* kLog = "/.crosspoint/powerprobe.log";

// Nominal cell, from docs/building-apps.md. The log carries the raw drop and
// the elapsed seconds beside the derived current precisely so this number can
// be wrong without invalidating the reading.
constexpr long kCellMilliampHours = 1100;

// Below this the gauge's own quantisation dominates: one 1/256 step over a few
// minutes prices out at an absurd current. Short sleeps are discarded rather
// than logged as noise.
constexpr long kMinElapsedSeconds = 600;

// A sleep longer than this is almost certainly a clock that was reset rather
// than a fortnight on the shelf, and averaging over it would hide the floor.
constexpr long kMaxElapsedSeconds = 14L * 24 * 3600;

constexpr const char* kLastSleep = "/.crosspoint/lastsleep.txt";
constexpr long kMinShownSeconds = 60;

// The sleep in progress: when it began, the battery then, and how often the
// device woke and went back by itself.
struct Mark {
  long epoch = 0;
  unsigned socQ8 = 0;
  unsigned millivolts = 0;
  unsigned wakes = 0;
};
Mark lastMark;  // what afterBoot() found
bool lastMarkValid = false;

#if !defined(SIMULATOR)
// The default constructor resolves the board's gauge. The simulator links its
// own BatteryMonitor with no cell behind it, so there nothing is read.
const BatteryMonitor& battery() {
  static const BatteryMonitor instance;
  return instance;
}
#endif

bool readSoc(uint16_t& socQ8) {
#if defined(SIMULATOR)
  (void)socQ8;
  return false;
#else
  return battery().readSocQ8(socQ8);
#endif
}

unsigned readMillivolts() {
#if defined(SIMULATOR)
  return 0;
#else
  return battery().readMillivolts();
#endif
}

}  // namespace

void beforeSleep(const bool resumed) {
  uint16_t socQ8 = 0;
  if (!readSoc(socQ8)) {
    // No reading means no measurement. Clear any stale mark so the next boot
    // does not price this sleep against a reading from two sleeps ago.
    Storage.remove(kMark);
    return;
  }
  Mark mark;
  if (resumed && lastMarkValid) {
    mark = lastMark;
    ++mark.wakes;
  } else {
    mark.epoch = static_cast<long>(std::time(nullptr));
    mark.socQ8 = socQ8;
    mark.millivolts = readMillivolts();
  }
  char line[64];
  std::snprintf(line, sizeof(line), "%ld %u %u %u\n", mark.epoch, mark.socQ8, mark.millivolts, mark.wakes);
  if (!Storage.writeFile(kMark, String(line))) LOG_ERR("PWRPROBE", "could not stamp the mark");
}

void afterBoot() {
  if (!Storage.exists(kMark)) return;

  char buf[64] = {0};
  const size_t read = Storage.readFileToBuffer(kMark, buf, sizeof(buf) - 1);
  Storage.remove(kMark);  // one mark prices exactly one sleep, however it goes
  if (read == 0) return;

  // The first two are all that older marks carry.
  if (std::sscanf(buf, "%ld %u %u %u", &lastMark.epoch, &lastMark.socQ8, &lastMark.millivolts, &lastMark.wakes) < 2) {
    return;
  }
  lastMarkValid = true;
  const unsigned thenSocQ8 = lastMark.socQ8;

  uint16_t nowSocQ8 = 0;
  if (!readSoc(nowSocQ8)) return;

  const long elapsed = static_cast<long>(std::time(nullptr)) - lastMark.epoch;
  if (elapsed >= kMinShownSeconds && elapsed <= kMaxElapsedSeconds) {
    char text[128];
    const int used =
        std::snprintf(text, sizeof(text), "%ldh%02ld, %u%% to %u%%\n%u to %u mV", elapsed / 3600, elapsed / 60 % 60,
                      thenSocQ8 >> 8, static_cast<unsigned>(nowSocQ8 >> 8), lastMark.millivolts, readMillivolts());
    if (lastMark.wakes > 0) {
      std::snprintf(text + used, sizeof(text) - static_cast<size_t>(used), ", woke %ux", lastMark.wakes);
    }
    if (!Storage.writeFile(kLastSleep, String(text))) LOG_ERR("PWRPROBE", "could not save the last sleep");
  }
  if (elapsed < kMinElapsedSeconds || elapsed > kMaxElapsedSeconds) return;

  // Charging, or a gauge that re-modelled upward, gives a negative drop. That
  // is not a floor measurement, so it is logged as such rather than as a
  // nonsense current.
  const long dropQ8 = static_cast<long>(thenSocQ8) - static_cast<long>(nowSocQ8);

  char line[160];
  if (dropQ8 <= 0) {
    std::snprintf(line, sizeof(line), "elapsed=%lds dropQ8=%ld (charged or re-modelled, no reading)\n", elapsed,
                  dropQ8);
  } else {
    // uA = drop_percent/100 * cell_mAh * 3600 * 1000 / elapsed, with the Q8
    // divisor folded in. 64-bit because the numerator passes 2^31 for any
    // drop worth logging.
    const long long microamps = microampsFrom(dropQ8, elapsed, kCellMilliampHours);
    std::snprintf(line, sizeof(line), "elapsed=%lds dropQ8=%ld cell=%ldmAh -> %llduA\n", elapsed, dropQ8,
                  kCellMilliampHours, microamps);
    LOG_INF("PWRPROBE", "slept %lds, drew about %lluuA", elapsed, static_cast<unsigned long long>(microamps));
  }

  HalFile file;
  if (Storage.openFileForAppend("PWRPROBE", kLog, file)) file.print(line);
}

std::string batteryText() {
#if defined(SIMULATOR)
  return "-";
#else
  uint16_t socQ8 = 0;
  if (!readSoc(socQ8)) return "-";
  char text[48];
  int used = std::snprintf(text, sizeof(text), "%u%%, %u mV", static_cast<unsigned>(socQ8 >> 8), readMillivolts());
  int16_t milliamps = 0;
  if (battery().readMilliamps(milliamps)) {
    used += std::snprintf(text + used, sizeof(text) - static_cast<size_t>(used), ", %d mA", milliamps);
  }
  if (BatteryMonitor::gaugeWasReset()) {
    std::snprintf(text + used, sizeof(text) - static_cast<size_t>(used), ", gauge reset");
  }
  return text;
#endif
}

void lastSleepText(std::string& charge, std::string& volts) {
  charge = volts = "-";
  char text[128] = {0};
  if (!Storage.exists(kLastSleep) || Storage.readFileToBuffer(kLastSleep, text, sizeof(text) - 1) == 0) return;
  char* const newline = std::strchr(text, '\n');
  if (!newline) return;
  *newline = '\0';
  charge = text;
  volts = newline + 1;
}

}  // namespace powerprobe
