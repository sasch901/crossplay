#pragma once

#include <cstddef>
#include <cstdint>

// The LilyGo T5 S3 Pro's SX1262, receiving only. Off unless begin() was called.
//
// The radio shares its SPI bus with the SD card, so every transfer here holds
// the storage lock. The Lite model has no radio and answers NoRadio.
class HalLora {
 public:
  enum class Status : uint8_t { Off, Ready, NoRadio, Failed };

  struct Config {
    float frequencyMhz;
    float bandwidthKhz;
    uint8_t spreadingFactor;
    uint8_t codingRate;
    uint8_t syncWord;
    uint16_t preambleLength;
  };

  static HalLora& getInstance();

  // Powers the radio and starts listening.
  Status begin(const Config& config);
  // Cuts its power. The GPS shares that switch and goes with it.
  void end();
  Status status() const { return status_; }

  // The packet that arrived since the last call, or 0. The radio holds one, so
  // call this from every loop pass. Damaged packets are dropped.
  size_t receive(uint8_t* buffer, size_t capacity, int8_t& rssiDbm, int8_t& snrDb);

 private:
  Status status_ = Status::Off;
};

#define Lora HalLora::getInstance()
