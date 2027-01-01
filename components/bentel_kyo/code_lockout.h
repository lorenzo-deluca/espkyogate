/*
 * Limits how fast alarm codes can be guessed, kept standalone so it can be
 * unit-tested without pulling in the ESPHome framework (see cp437.h).
 */

#pragma once

#include <array>
#include <cstdint>

namespace esphome {
namespace bentel_kyo {

// Limits the codes that can be tried, over all the partitions together: trying a code on
// each partition in turn gives no extra attempts.
// The first wrong codes are free, to forgive typos. From then on every wrong code locks
// code entry, for twice as long each time up to a maximum.
// The wrong codes are counted by partition, so that a valid code does not forgive
// those of partitions it has no power over. Otherwise whoever knows the code of one partition could use it
// to keep guessing the code of another.
class CodeLockout {
 public:
  static constexpr uint8_t PARTITIONS = 8;
  static constexpr uint8_t FREE_ATTEMPTS = 5;
  static constexpr uint32_t FIRST_LOCK_MS = 30 * 1000;
  static constexpr uint32_t MAX_LOCK_MS = 15 * 60 * 1000;

  using Failures = std::array<uint8_t, PARTITIONS>;

  // Resume after a reboot. The time already waited is not known, so a lock starts over.
  void restore(const Failures &failures, uint32_t now) {
    this->failures_ = failures;
    this->start_lock_(now);
  }

  // Time left before another code is accepted, 0 if not locked
  uint32_t remaining_ms(uint32_t now) {
    if (now - this->lock_start_ms_ >= this->lock_ms_)
      this->lock_ms_ = 0;
    return this->lock_ms_ == 0 ? 0 : this->lock_ms_ - (now - this->lock_start_ms_);
  }

  // partition is 1-based
  void record_failure(uint8_t partition, uint32_t now) {
    uint8_t &count = this->failures_[partition - 1];
    if (count < UINT8_MAX)
      count++;
    this->start_lock_(now);
  }

  // Forget the wrong codes of a partition (1-based), without ending a running lock.
  // Returns whether there were any.
  bool forgive(uint8_t partition) {
    uint8_t &count = this->failures_[partition - 1];
    const bool changed = count > 0;
    count = 0;
    return changed;
  }

  const Failures &failures() const { return this->failures_; }

  uint16_t total_failures() const {
    uint16_t total = 0;
    for (uint8_t count : this->failures_)
      total += count;
    return total;
  }

 protected:
  void start_lock_(uint32_t now) {
    const uint16_t total = this->total_failures();
    this->lock_start_ms_ = now;
    this->lock_ms_ = 0;
    if (total < FREE_ATTEMPTS)
      return;
    this->lock_ms_ = FIRST_LOCK_MS;
    for (uint16_t i = FREE_ATTEMPTS; i < total && this->lock_ms_ < MAX_LOCK_MS; i++)
      this->lock_ms_ *= 2;
    if (this->lock_ms_ > MAX_LOCK_MS)
      this->lock_ms_ = MAX_LOCK_MS;
  }

  uint32_t lock_start_ms_{0};
  uint32_t lock_ms_{0};  // 0 = not locked
  Failures failures_{};  // wrong codes of each partition since its last valid one
};

}  // namespace bentel_kyo
}  // namespace esphome
