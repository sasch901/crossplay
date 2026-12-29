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

int8_t rounded(const float value) { return static_cast<int8_t>(std::lround(std::clamp(value, -127.0f, 127.0f))); }

}  // namespace

HalLora::Status HalLora::begin(const Config& config) {
  if (status_ == Status::Ready) return status_;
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
    if (state == RADIOLIB_ERR_NONE) state = radio().startReceive();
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

size_t HalLora::receive(uint8_t* buffer, const size_t capacity, int8_t& rssiDbm, int8_t& snrDb) {
  if (status_ != Status::Ready || digitalRead(T5S3_LORA_IRQ) == LOW) return 0;
  BusLock lock;
  const size_t length = std::min(radio().getPacketLength(), capacity);
  const int16_t state = radio().readData(buffer, length);
  rssiDbm = rounded(radio().getRSSI());
  snrDb = rounded(radio().getSNR());
  const int16_t restarted = radio().startReceive();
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
