#include "HalLora.h"

#include <BoardConfig.h>

HalLora& HalLora::getInstance() {
  static HalLora instance;
  return instance;
}

#if FREEINK_DEVICE_LILYGO
#include <Arduino.h>
#include <BoardT5S3.h>
#include <HalStorage.h>
#include <Logging.h>
#include <RadioLib.h>
#include <SPI.h>

#include <algorithm>
#include <cmath>

namespace {

constexpr uint32_t SPI_HZ = 4000000;
constexpr float TCXO_VOLTS = 2.4f;
constexpr int8_t LOWEST_POWER_DBM = -9;
constexpr uint32_t SAMPLE_MS = 250;
constexpr RadioLibIrqFlags_t RX_FLAGS = RADIOLIB_IRQ_RX_DEFAULT_FLAGS | (1UL << RADIOLIB_IRQ_PREAMBLE_DETECTED);
// Cleared together: a header error left standing without its valid successor
// would make readData() refuse a good packet.
constexpr uint32_t SURVEY_FLAGS =
    RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED | RADIOLIB_SX126X_IRQ_HEADER_VALID | RADIOLIB_SX126X_IRQ_HEADER_ERR;

struct BusLock {
  BusLock() { Storage.lockBus(); }
  ~BusLock() { Storage.unlockBus(); }
  BusLock(const BusLock&) = delete;
  BusLock& operator=(const BusLock&) = delete;
};

// Passing SPI keeps RadioLib from starting the bus itself: the card did.
SX1262& radio() {
  static Module module(T5S3_LORA_CS, T5S3_LORA_IRQ, T5S3_LORA_RST, T5S3_LORA_BUSY, SPI,
                       SPISettings(SPI_HZ, MSBFIRST, SPI_MODE0));
  static SX1262 instance(&module);
  return instance;
}

// DIO1 rises for a finished packet only; the other flags are read by polling.
int16_t listen() {
  return radio().startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF, RX_FLAGS, RADIOLIB_IRQ_RX_DEFAULT_MASK, 0);
}

int8_t rounded(const float value) { return static_cast<int8_t>(std::lround(std::clamp(value, -127.0f, 127.0f))); }

}  // namespace

HalLora::Status HalLora::begin(const Config& config) {
  if (status_ == Status::Ready) return status_;
  survey_ = Survey{};
  sampledAtMs_ = millis();
  if (!BoardT5S3::writePca9535Pin(PCA9535_IO00_LORA_GPS_EN, true)) {
    LOG_ERR("LORA", "power switch did not answer");
    return status_ = Status::Failed;
  }
  delay(20);

  int16_t state = RADIOLIB_ERR_NONE;
  {
    BusLock lock;
    state = radio().begin(config.frequencyMhz, config.bandwidthKhz, config.spreadingFactor, config.codingRate,
                          config.syncWord, LOWEST_POWER_DBM, config.preambleLength, TCXO_VOLTS);
    if (state == RADIOLIB_ERR_NONE) state = radio().setDio2AsRfSwitch(true);
    if (state == RADIOLIB_ERR_NONE) state = radio().setRxBoostedGainMode(true);
    if (state == RADIOLIB_ERR_NONE) state = listen();
  }
  if (state != RADIOLIB_ERR_NONE) {
    LOG_ERR("LORA", "SX1262 start failed: %d", state);
    end();
    return status_ = state == RADIOLIB_ERR_CHIP_NOT_FOUND ? Status::NoRadio : Status::Failed;
  }
  LOG_INF("LORA", "listening on %.3f MHz", static_cast<double>(config.frequencyMhz));
  return status_ = Status::Ready;
}

void HalLora::end() {
  // Held across the switch: the card is unreadable while a transfer meets the
  // radio's chip select anywhere but high.
  BusLock lock;
  BoardT5S3::disableGpsLora();
  status_ = Status::Off;
}

void HalLora::count(const uint32_t irqFlags) {
  if (irqFlags & RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED) ++survey_.signals;
  if (irqFlags & RADIOLIB_SX126X_IRQ_HEADER_VALID) ++survey_.matching;
  if (irqFlags & (RADIOLIB_SX126X_IRQ_HEADER_ERR | RADIOLIB_SX126X_IRQ_CRC_ERR)) ++survey_.damaged;
}

void HalLora::sample() {
  if (millis() - sampledAtMs_ < SAMPLE_MS) return;
  sampledAtMs_ = millis();
  BusLock lock;
  const uint32_t flags = radio().getIrqFlags();
  // A packet that finished just now is counted with its own flags.
  if (flags & RADIOLIB_SX126X_IRQ_RX_DONE) return;
  if (flags & SURVEY_FLAGS) {
    radio().clearIrqFlags(flags & SURVEY_FLAGS);
    count(flags);
  }
  const int8_t noise = rounded(radio().getRSSI(false));
  survey_.lowestDbm = survey_.measured ? std::min(survey_.lowestDbm, noise) : noise;
  survey_.highestDbm = survey_.measured ? std::max(survey_.highestDbm, noise) : noise;
  survey_.noiseDbm = noise;
  survey_.measured = true;
}

size_t HalLora::receive(uint8_t* buffer, const size_t capacity, int8_t& rssiDbm, int8_t& snrDb) {
  if (status_ != Status::Ready) return 0;
  if (digitalRead(T5S3_LORA_IRQ) == LOW) {
    sample();
    return 0;
  }
  BusLock lock;
  count(radio().getIrqFlags());
  const size_t length = std::min(radio().getPacketLength(), capacity);
  const int16_t state = radio().readData(buffer, length);
  rssiDbm = rounded(radio().getRSSI());
  snrDb = rounded(radio().getSNR());
  const int16_t restarted = listen();
  if (restarted != RADIOLIB_ERR_NONE) {
    LOG_ERR("LORA", "could not go back to listening: %d", restarted);
    status_ = Status::Failed;
  }
  if (state != RADIOLIB_ERR_NONE) {
    LOG_DBG("LORA", "dropped a damaged packet: %d", state);
    return 0;
  }
  return length;
}

#else

HalLora::Status HalLora::begin(const Config&) { return status_ = Status::NoRadio; }
void HalLora::end() { status_ = Status::Off; }
size_t HalLora::receive(uint8_t*, size_t, int8_t&, int8_t&) { return 0; }

#endif
