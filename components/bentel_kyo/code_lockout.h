/*
 * Limits how fast alarm codes can be guessed, kept standalone so it can be
 * unit-tested without pulling in the ESPHome framework (see cp437.h).
 */

#pragma once

#include <cstdint>

namespace esphome {
namespace bentel_kyo {

// The first wrong codes are free, to forgive typos. From then on every wrong code locks
// code entry, for twice as long each time up to a maximum. A valid code starts over.
class CodeLockout {
 public:
  static constexpr uint8_t FREE_ATTEMPTS = 5;
  static constexpr uint32_t FIRST_LOCK_MS = 30 * 1000;
  static constexpr uint32_t MAX_LOCK_MS = 15 * 60 * 1000;

  // Resume after a reboot. The time already waited is not known, so a lock starts over.
  void restore(uint8_t failures, uint32_t now) {
    this->failures_ = failures;
    this->start_lock_(now);
  }

  // Time left before another code is accepted, 0 if not locked
  uint32_t remaining_ms(uint32_t now) {
    if (now - this->lock_start_ms_ >= this->lock_ms_)
      this->lock_ms_ = 0;
    return this->lock_ms_ == 0 ? 0 : this->lock_ms_ - (now - this->lock_start_ms_);
  }

  void record_failure(uint32_t now) {
    if (this->failures_ < UINT8_MAX)
      this->failures_++;
    this->start_lock_(now);
  }

  void reset() {
    this->failures_ = 0;
    this->lock_ms_ = 0;
  }

  uint8_t failures() const { return this->failures_; }

 protected:
  void start_lock_(uint32_t now) {
    this->lock_start_ms_ = now;
    this->lock_ms_ = 0;
    if (this->failures_ < FREE_ATTEMPTS)
      return;
    this->lock_ms_ = FIRST_LOCK_MS;
    for (uint8_t i = FREE_ATTEMPTS; i < this->failures_ && this->lock_ms_ < MAX_LOCK_MS; i++)
      this->lock_ms_ *= 2;
    if (this->lock_ms_ > MAX_LOCK_MS)
      this->lock_ms_ = MAX_LOCK_MS;
  }

  uint32_t lock_start_ms_{0};
  uint32_t lock_ms_{0};  // 0 = not locked
  uint8_t failures_{0};  // consecutive wrong codes
};

}  // namespace bentel_kyo
}  // namespace esphome
