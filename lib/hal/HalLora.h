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

  // What the receiver notices besides whole packets, since begin(). Noise can
  // pass for a signal now and then; a matching one had this Config's header.
  struct Survey {
    bool measured = false;
    int8_t noiseDbm = 0;
    int8_t lowestDbm = 0;
    int8_t highestDbm = 0;
    uint32_t signals = 0;
    uint32_t matching = 0;
    uint32_t damaged = 0;
  };

  static HalLora& getInstance();

  // Powers the radio and starts listening.
  Status begin(const Config& config);
  // Cuts its power. The GPS shares that switch and goes with it.
  void end();
  Status status() const { return status_; }
  // Kept up to date by receive().
  const Survey& survey() const { return survey_; }

  // The packet that arrived since the last call, or 0. The radio holds one, so
  // call this from every loop pass. Damaged packets are dropped.
  size_t receive(uint8_t* buffer, size_t capacity, int8_t& rssiDbm, int8_t& snrDb);

 private:
  void count(uint32_t irqFlags);
  void sample();

  Status status_ = Status::Off;
  Survey survey_;
  uint32_t sampledAtMs_ = 0;
};

#define Lora HalLora::getInstance()
