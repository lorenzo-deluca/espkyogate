/*
 * Bentel KYO firmware upgrade protocol — standalone C++ reference implementation.
 *
 * Protocol specification: docs/FIRMWARE_UPGRADE_PROTOCOL.md
 * Timing constants match the official Bentel Kyo_Unit and RFH update tools.
 *
 * This header is platform-agnostic: it uses an abstract serial interface
 * (FirmwareUpgradeSerial) that must be implemented for the target platform
 * (Arduino, ESP-IDF, POSIX, etc.).
 *
 * License: GNU Affero General Public License v3.0 (same as espkyogate)
 */

#pragma once

#include <cstdint>
#include <cstring>

namespace bentel_kyo {
namespace firmware_upgrade {

// ============================================================================
// Constants
// ============================================================================

// Renesas H8S/2373 flash layout (external NOR)
static constexpr uint16_t FLASH_BASE = 0x2000;
static constexpr uint32_t FLASH_SIZE = 0xE000;  // 56 KB
static constexpr uint8_t  FLASH_ERASED = 0xFF;  // NOR flash erased state

// Baud rates
static constexpr uint32_t BAUD_NORMAL = 9600;
static constexpr uint32_t BAUD_FAST   = 38400;

// Target addresses for upgrade sub-payloads
static constexpr uint16_t ADDR_ENTER_PROG     = 0xF00A;
static constexpr uint16_t ADDR_SYSTEM_FILES   = 0xF780;
static constexpr uint16_t ADDR_PROG_FLAG      = 0xF00B;
static constexpr uint16_t ADDR_CONSTANTS      = 0x6140;
static constexpr uint16_t ADDR_EEPROM_CODE    = 0x6830;
static constexpr uint16_t ADDR_VECTORS        = 0x7E70;
static constexpr uint16_t ADDR_OPTIONS_1      = 0x7FFF;
static constexpr uint16_t ADDR_OPTIONS_2      = 0x0113;
static constexpr uint16_t ADDR_OPTIONS_3      = 0x7FFB;
static constexpr uint16_t ADDR_FACTORY_TRIGGER = 0x8000;

// Sub-payload sizes (extracted from firmware image)
static constexpr uint16_t SIZE_SYSTEM_FILES = 162;
static constexpr uint16_t SIZE_EEPROM_RAW   = 1326;
static constexpr uint16_t SIZE_EEPROM_SEND  = 2000;  // zero-padded for raw transfer
static constexpr uint16_t SIZE_CONSTANTS    = 1031;
static constexpr uint16_t SIZE_EEPROM_CODE  = 1470;
static constexpr uint16_t SIZE_VECTORS      = 390;

// Sub-payload source flash addresses (for extraction from firmware image)
static constexpr uint16_t SRC_SYSTEM_FILES = 0xF780;
static constexpr uint16_t SRC_EEPROM_RAW   = 0xE800;
static constexpr uint16_t SRC_CONSTANTS    = 0x6140;
static constexpr uint16_t SRC_EEPROM_CODE  = 0x6830;
static constexpr uint16_t SRC_VECTORS      = 0x7E70;

// Transfer parameters
static constexpr int CHUNK_SIZE     = 64;   // max bytes per standard write
static constexpr int RAW_BLOCK_SIZE = 128;  // firmware raw block size

// Timing (milliseconds) — matching the official Bentel Kyo_Unit and RFH tools
static constexpr uint32_t DELAY_INTER_CHUNK_MS  = 50;
static constexpr uint32_t DELAY_POST_WRITE_MS   = 100;
static constexpr uint32_t DELAY_POST_REOPEN_MS  = 250;
static constexpr uint32_t DELAY_RETRY_MS        = 2000;
static constexpr uint32_t DELAY_PRE_CLOSE_MS    = 3000;
static constexpr uint32_t DELAY_POST_CLOSE_MS   = 2000;
static constexpr uint32_t DELAY_RESET_WAIT_MS   = 4000;
static constexpr uint32_t DELAY_RESET_POLL_MS   = 500;
static constexpr uint32_t DELAY_FACTORY_MS      = 2000;
static constexpr int      WRITE_RETRIES         = 3;
static constexpr int      RESET_POLL_MAX        = 30;
static constexpr int      RESET_POLL_ABORT      = 29;    // original aborts at 0x1D
static constexpr uint32_t TIMEOUT_DEFAULT_MS    = 5000;

// RFH executable firmware payload offsets
struct RfhPayload {
  uint32_t file_offset;
  uint32_t size;
  const char *version;
};

static constexpr RfhPayload RFH_KYO8  = {0x095FD6, 57344, "2.11"};
static constexpr RfhPayload RFH_KYO32 = {0x0A3FBA, 57344, "2.13"};

// ============================================================================
// Abstract serial interface — implement for your platform
// ============================================================================

class FirmwareUpgradeSerial {
 public:
  virtual ~FirmwareUpgradeSerial() = default;

  /// Send exactly `len` bytes. Returns true on success.
  virtual bool write(const uint8_t *data, int len) = 0;

  /// Read up to `len` bytes within `timeout_ms`. Returns bytes actually read.
  virtual int read(uint8_t *buf, int len, uint32_t timeout_ms) = 0;

  /// Discard all pending input bytes.
  virtual void flush_input() = 0;

  /// Close the serial port.
  virtual void close() = 0;

  /// Reopen the serial port at the given baud rate (8E1).
  /// Must work after close() has been called.
  virtual bool reopen(uint32_t baud_rate) = 0;

  /// Sleep for `ms` milliseconds.
  virtual void delay_ms(uint32_t ms) = 0;
};

// ============================================================================
// Progress callback
// ============================================================================

/// Called at each major step. `step` is a short label, `current` and `total`
/// indicate progress within that step (both 0 for one-shot steps).
using ProgressCallback = void (*)(const char *step, int current, int total);

// ============================================================================
// Frame builders
// ============================================================================

/// Additive byte checksum.
inline uint8_t checksum(const uint8_t *data, int len) {
  uint8_t sum = 0;
  for (int i = 0; i < len; i++)
    sum += data[i];
  return sum;
}

/// Build a standard write frame into `out`. Returns frame length.
/// Max data_len for normal writes: 64. For upgrade sub-payloads: up to ~2000.
/// `out` must have room for 7 + data_len bytes.
inline int build_write_frame(uint8_t *out, uint16_t address,
                             const uint8_t *data, int data_len) {
  out[0] = 0x0F;
  out[1] = address & 0xFF;
  out[2] = (address >> 8) & 0xFF;
  out[3] = (data_len - 1) & 0xFF;
  out[4] = ((data_len - 1) >> 8) & 0xFF;
  out[5] = checksum(out, 5);
  memcpy(out + 6, data, data_len);
  out[6 + data_len] = checksum(data, data_len);
  return 7 + data_len;
}

/// Build a standard read frame into `out` (always 6 bytes).
inline void build_read_frame(uint8_t *out, uint16_t address, int count) {
  out[0] = 0xF0;
  out[1] = address & 0xFF;
  out[2] = (address >> 8) & 0xFF;
  out[3] = (count - 1) & 0xFF;
  out[4] = ((count - 1) >> 8) & 0xFF;
  out[5] = checksum(out, 5);
}

/// Build a 6-byte handshake frame into `out`.
inline void build_handshake(uint8_t *out, uint8_t cmd1, uint8_t cmd2) {
  out[0] = cmd1;
  out[1] = cmd2;
  out[2] = 0;
  out[3] = 0;
  out[4] = 0;
  out[5] = (uint8_t)(cmd1 + cmd2);
}

// ============================================================================
// Firmware image helpers
// ============================================================================

/// Extract a sub-payload from a firmware image.
/// `fw` is the raw firmware data, `fw_len` its size (should be FLASH_SIZE).
/// Returns a pointer into `fw` at the given flash address, or nullptr on
/// out-of-bounds.
inline const uint8_t *extract_payload(const uint8_t *fw, uint32_t fw_len,
                                      uint16_t flash_addr, uint16_t size) {
  uint32_t offset = flash_addr - FLASH_BASE;
  if (offset + size > fw_len)
    return nullptr;
  return fw + offset;
}

// ============================================================================
// FirmwareUpgrader — the upgrade state machine
// ============================================================================

enum class UpgradeResult : uint8_t {
  OK = 0,
  ERR_ENTER_PROG,
  ERR_SYSTEM_FILES,
  ERR_PROG_FLAG,
  ERR_SERIAL_REOPEN,
  ERR_EEPROM_RAW,
  ERR_FIRMWARE_BLOCK,
  ERR_FIRMWARE_END,
  ERR_RESET_TIMEOUT,
  ERR_CONSTANTS,
  ERR_EEPROM_CODE,
  ERR_VECTORS,
  ERR_OPTIONS,
  ERR_FACTORY_TRIGGER,
  ERR_EXIT_PROG,
  ERR_PAYLOAD_EXTRACT,
};

class FirmwareUpgrader {
 public:
  FirmwareUpgrader(FirmwareUpgradeSerial &serial, ProgressCallback progress = nullptr)
      : serial_(serial), progress_(progress) {}

  /// Run the full 15-step upgrade sequence.
  ///
  /// `firmware` points to the raw firmware image (up to 56 KB).
  /// `firmware_len` is its actual size; it will be zero-padded to 56 KB
  /// internally during transfer.
  ///
  /// Returns UpgradeResult::OK on success.
  UpgradeResult upgrade(const uint8_t *firmware, uint32_t firmware_len) {
    if (firmware_len > FLASH_SIZE)
      return UpgradeResult::ERR_PAYLOAD_EXTRACT;

    // Extract sub-payloads from firmware image
    const uint8_t *system_files = extract_payload(firmware, firmware_len,
                                                  SRC_SYSTEM_FILES, SIZE_SYSTEM_FILES);
    const uint8_t *eeprom_raw = extract_payload(firmware, firmware_len,
                                                SRC_EEPROM_RAW, SIZE_EEPROM_RAW);
    const uint8_t *constants = extract_payload(firmware, firmware_len,
                                               SRC_CONSTANTS, SIZE_CONSTANTS);
    const uint8_t *eeprom_code = extract_payload(firmware, firmware_len,
                                                 SRC_EEPROM_CODE, SIZE_EEPROM_CODE);
    const uint8_t *vectors = extract_payload(firmware, firmware_len,
                                             SRC_VECTORS, SIZE_VECTORS);
    if (!system_files || !eeprom_raw || !constants || !eeprom_code || !vectors)
      return UpgradeResult::ERR_PAYLOAD_EXTRACT;

    // ---- Step 1: Enter programming mode ----
    progress("enter_prog", 0, 1);
    uint8_t one = 0x01;
    if (!write_data(ADDR_ENTER_PROG, &one, 1))
      return UpgradeResult::ERR_ENTER_PROG;
    progress("enter_prog", 1, 1);

    // ---- Step 2: Send system files ----
    progress("system_files", 0, SIZE_SYSTEM_FILES);
    if (!write_chunked(ADDR_SYSTEM_FILES, system_files, SIZE_SYSTEM_FILES))
      return UpgradeResult::ERR_SYSTEM_FILES;

    // ---- Step 3: Write programming flag ----
    if (!write_data(ADDR_PROG_FLAG, &one, 1))
      return UpgradeResult::ERR_PROG_FLAG;

    // ---- Step 4: Switch to 38400 baud ----
    serial_.close();
    if (!serial_.reopen(BAUD_FAST))
      return UpgradeResult::ERR_SERIAL_REOPEN;
    serial_.delay_ms(DELAY_POST_REOPEN_MS);

    // ---- Step 5: Send pre-flash EEPROM code (raw, no framing) ----
    progress("eeprom_raw", 0, SIZE_EEPROM_SEND);
    if (!send_raw_data(eeprom_raw, SIZE_EEPROM_RAW, SIZE_EEPROM_SEND))
      return UpgradeResult::ERR_EEPROM_RAW;

    // ---- Step 6: Serial reconnect ----
    serial_.delay_ms(DELAY_PRE_CLOSE_MS);
    serial_.close();
    serial_.delay_ms(DELAY_POST_CLOSE_MS);
    if (!serial_.reopen(BAUD_FAST))
      return UpgradeResult::ERR_SERIAL_REOPEN;

    // ---- Step 7: Transfer firmware in 128-byte raw blocks ----
    {
      UpgradeResult r = send_firmware(firmware, firmware_len);
      if (r != UpgradeResult::OK)
        return r;
    }

    // ---- Step 8: Wait for panel reset ----
    serial_.close();
    serial_.delay_ms(DELAY_RESET_WAIT_MS);
    if (!serial_.reopen(BAUD_NORMAL))
      return UpgradeResult::ERR_SERIAL_REOPEN;
    serial_.delay_ms(1000);

    if (!wait_for_reset())
      return UpgradeResult::ERR_RESET_TIMEOUT;
    serial_.delay_ms(1000);

    // ---- Step 9: Transfer constants ----
    progress("constants", 0, SIZE_CONSTANTS);
    if (!write_chunked(ADDR_CONSTANTS, constants, SIZE_CONSTANTS))
      return UpgradeResult::ERR_CONSTANTS;

    // ---- Step 10: Transfer EEPROM code ----
    progress("eeprom_code", 0, SIZE_EEPROM_CODE);
    if (!write_chunked(ADDR_EEPROM_CODE, eeprom_code, SIZE_EEPROM_CODE))
      return UpgradeResult::ERR_EEPROM_CODE;

    // ---- Step 11: Transfer vectors ----
    progress("vectors", 0, SIZE_VECTORS);
    if (!write_chunked(ADDR_VECTORS, vectors, SIZE_VECTORS))
      return UpgradeResult::ERR_VECTORS;

    // ---- Step 12: Write options ----
    {
      uint8_t opt1 = 0x00;
      uint8_t opt2[3] = {0x00, 0x25, 0xFF};
      uint8_t opt3 = 0xF0;
      if (!write_data(ADDR_OPTIONS_1, &opt1, 1) ||
          !write_data(ADDR_OPTIONS_2, opt2, 3) ||
          !write_data(ADDR_OPTIONS_3, &opt3, 1))
        return UpgradeResult::ERR_OPTIONS;
    }

    // ---- Step 13: Factory parameters trigger ----
    serial_.delay_ms(DELAY_FACTORY_MS);
    {
      uint8_t ff = 0xFF;
      write_data(ADDR_FACTORY_TRIGGER, &ff, 1);  // may not echo
    }

    // ---- Step 14: Exit programming mode ----
    if (!handshake(0x3C, 0x03))
      return UpgradeResult::ERR_EXIT_PROG;

    // ---- Step 15: Close serial ----
    serial_.close();
    progress("done", 1, 1);

    return UpgradeResult::OK;
  }

 private:
  FirmwareUpgradeSerial &serial_;
  ProgressCallback progress_;

  void progress(const char *step, int cur, int total) {
    if (progress_)
      progress_(step, cur, total);
  }

  /// Send a handshake and verify 6-byte echo.
  bool handshake(uint8_t cmd1, uint8_t cmd2) {
    uint8_t frame[6];
    build_handshake(frame, cmd1, cmd2);
    serial_.flush_input();
    if (!serial_.write(frame, 6))
      return false;
    uint8_t resp[6];
    int n = serial_.read(resp, 6, TIMEOUT_DEFAULT_MS);
    return n == 6 && memcmp(frame, resp, 6) == 0;
  }

  /// Write data using the standard protocol frame with retries.
  bool write_data(uint16_t address, const uint8_t *data, int len) {
    uint8_t frame[7 + 64];  // max 64-byte payload
    int flen = build_write_frame(frame, address, data, len);

    for (int attempt = 0; attempt < WRITE_RETRIES; attempt++) {
      serial_.flush_input();
      if (!serial_.write(frame, flen))
        continue;

      uint8_t echo[6];
      int n = serial_.read(echo, 6, TIMEOUT_DEFAULT_MS);
      if (n == 6 && memcmp(echo, frame, 6) == 0) {
        serial_.delay_ms(DELAY_POST_WRITE_MS);
        return true;
      }

      if (attempt + 1 < WRITE_RETRIES)
        serial_.delay_ms(DELAY_RETRY_MS);
    }
    return false;
  }

  /// Write data in 64-byte chunks with inter-chunk delay.
  bool write_chunked(uint16_t base_addr, const uint8_t *data, int total) {
    int offset = 0;
    while (offset < total) {
      int chunk = total - offset;
      if (chunk > CHUNK_SIZE)
        chunk = CHUNK_SIZE;

      if (!write_data(base_addr + offset, data + offset, chunk))
        return false;

      offset += chunk;
      progress(nullptr, offset, total);

      if (offset < total)
        serial_.delay_ms(DELAY_INTER_CHUNK_MS);
    }
    return true;
  }

  /// Send raw data burst (no protocol framing) and verify 1-byte checksum.
  bool send_raw_data(const uint8_t *data, int data_len, int send_len) {
    uint8_t chk = checksum(data, data_len);

    // Zero-pad to send_len
    // For ESP32: stack-allocate is risky for 2000 bytes; implementations
    // should use heap or a pre-allocated buffer. This reference uses a
    // static buffer sized for the largest known payload (2000 bytes).
    static uint8_t buf[SIZE_EEPROM_SEND];
    memset(buf, 0, sizeof(buf));
    memcpy(buf, data, data_len);

    serial_.flush_input();
    if (!serial_.write(buf, send_len))
      return false;

    uint8_t resp;
    int n = serial_.read(&resp, 1, TIMEOUT_DEFAULT_MS);
    return n == 1 && resp == chk;
  }

  /// Transfer the full firmware image in 128-byte raw blocks.
  UpgradeResult send_firmware(const uint8_t *fw, uint32_t fw_len) {
    // Pad to full flash size
    static uint8_t padded[FLASH_SIZE];
    memset(padded, FLASH_ERASED, FLASH_SIZE);
    memcpy(padded, fw, fw_len);

    int total_blocks = FLASH_SIZE / RAW_BLOCK_SIZE;  // 448
    progress("firmware", 0, total_blocks);

    for (int i = 0; i < total_blocks; i++) {
      const uint8_t *block = padded + (i * RAW_BLOCK_SIZE);
      uint8_t chk = checksum(block, RAW_BLOCK_SIZE);

      // Frame: [128 data] [0x00] [0x00]
      uint8_t frame[RAW_BLOCK_SIZE + 2];
      memcpy(frame, block, RAW_BLOCK_SIZE);
      frame[RAW_BLOCK_SIZE] = 0x00;
      frame[RAW_BLOCK_SIZE + 1] = 0x00;

      serial_.flush_input();
      if (!serial_.write(frame, sizeof(frame)))
        return UpgradeResult::ERR_FIRMWARE_BLOCK;

      uint8_t resp;
      int n = serial_.read(&resp, 1, TIMEOUT_DEFAULT_MS);
      if (n != 1 || resp != chk)
        return UpgradeResult::ERR_FIRMWARE_BLOCK;

      progress("firmware", i + 1, total_blocks);
    }

    // End marker: [128 × 0x00] [0x00] [0x01]
    uint8_t end_frame[RAW_BLOCK_SIZE + 2];
    memset(end_frame, 0, sizeof(end_frame));
    end_frame[RAW_BLOCK_SIZE + 1] = 0x01;

    serial_.flush_input();
    if (!serial_.write(end_frame, sizeof(end_frame)))
      return UpgradeResult::ERR_FIRMWARE_END;

    uint8_t resp;
    int n = serial_.read(&resp, 1, TIMEOUT_DEFAULT_MS);
    if (n != 1 || resp != 0x01)
      return UpgradeResult::ERR_FIRMWARE_END;

    return UpgradeResult::OK;
  }

  /// Poll for panel to become responsive after reset.
  bool wait_for_reset() {
    progress("reset_wait", 0, RESET_POLL_MAX);

    for (int attempt = 0; attempt < RESET_POLL_MAX; attempt++) {
      progress("reset_wait", attempt, RESET_POLL_MAX);

      // Try a read at 0x0001 (10 bytes)
      uint8_t frame[6];
      build_read_frame(frame, 0x0001, 10);
      serial_.flush_input();
      serial_.write(frame, 6);

      uint8_t resp[17];  // 6 echo + 10 data + 1 checksum
      int n = serial_.read(resp, 17, 2000);
      if (n >= 17)
        return true;

      serial_.delay_ms(DELAY_RESET_POLL_MS);

      if (attempt >= RESET_POLL_ABORT)
        return false;

      // After attempt 15, try handshake recovery
      if (attempt > 15) {
        if (handshake(0x3C, 0xC4))
          handshake(0x3C, 0x03);
      }
    }
    return false;
  }
};

}  // namespace firmware_upgrade
}  // namespace bentel_kyo
