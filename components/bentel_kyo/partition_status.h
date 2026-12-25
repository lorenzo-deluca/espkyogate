/*
 * Partition-status response validity checks, kept standalone so they can be
 * unit-tested without pulling in the ESPHome framework (see cp437.h).
 */

#pragma once

#include <cstdint>
#include <cstring>

namespace esphome {
namespace bentel_kyo {

// A configured partition is always in exactly one of armed_total/armed_partial/
// armed_partial_delay0/disarmed, so a real response always has at least one bit set
// across rx[6..9]. All-zero across all four means the queried register isn't mapped
// on this panel (issue #122: some KYO32 non-G units read all-zero at 0x14EC, where
// 0x1502 is the register that actually carries partition data).
inline bool partition_status_bits_all_absent(const uint8_t *rx) {
  return (rx[6] | rx[7] | rx[8] | rx[9]) == 0;
}

// True if rx is a complete, uncorrupted answer to the 6-byte read request cmd that says
// how the partitions are armed: arming commands are built from it.
inline bool partition_status_frame_valid(const uint8_t *rx, int count, const uint8_t *cmd, int expected_len) {
  if (count != expected_len || memcmp(rx, cmd, 6) != 0)
    return false;
  uint8_t checksum = 0;
  for (int i = 6; i < count - 1; i++)
    checksum += rx[i];
  return checksum == rx[count - 1] && !partition_status_bits_all_absent(rx);
}

}  // namespace bentel_kyo
}  // namespace esphome
