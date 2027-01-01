# Bentel KYO Firmware Upgrade Protocol

Protocol specification for the firmware upgrade path used by the
official Bentel `RFH_Kyo*.exe` update tools and `Kyo_Unit 5.5`
programming software.

> **⚠️ WARNING**: Firmware upgrade is a destructive operation. If the
> process fails midway (power loss, serial disconnection, wrong firmware
> file), the panel may become permanently unresponsive and require
> factory service. **Always have a known-good backup plan before
> attempting an upgrade.**

A working Python implementation is available at
[viperulez/bentel-kyo-python](https://github.com/viperulez/bentel-kyo-python)
(`bentel_kyo.firmware.FirmwareUpgrader`). A standalone C++ reference
header is included in this repository at [`tools/firmware_upgrade.h`](../tools/firmware_upgrade.h).

---

## 1. Target Hardware

| Property | Value |
|----------|-------|
| MCU | Freescale HCS08 MC9S08 family (8-bit, big-endian) |
| Flash range | `0x2000`–`0xFFFF` (56 KB) |
| Erased state | `0xFF` (NOR flash) |
| Models | KYO8 family (fw ≤ 2.11) and KYO32 family (fw ≤ 2.13) |

The same MCU and flash layout are shared across the entire KYO product
line. The RFH update tool ships two firmware payloads in the same
executable — one for KYO8 and one for KYO32. The upgrade protocol
itself is identical for both.

---

## 2. Physical Layer

The upgrade begins at the normal programming-protocol settings:

| Phase | Baud rate | Data | Parity | Stop |
|-------|-----------|------|--------|------|
| Steps 1–3 (setup) | 9600 | 8 | EVEN | 1 |
| Steps 4–7 (raw transfer) | **38400** | 8 | EVEN | 1 |
| Steps 8–13 (post-flash) | 9600 | 8 | EVEN | 1 |

The baud-rate switch happens by closing and reopening the serial port.
The panel automatically switches to 38400 after receiving the
programming flag at step 3.

---

## 3. Frame Formats

### 3.1 Standard Write Frame

Used for steps 1–3 and 9–12 (chunked data writes at 9600 baud):

```
[0x0F] [ADDR_LO] [ADDR_HI] [LEN-1_LO] [LEN-1_HI] [HDR_CHK] [DATA...] [PAYLOAD_CHK]
```

| Field | Size | Description |
|-------|------|-------------|
| Command | 1 | `0x0F` (write) |
| ADDR_LO | 1 | Low byte of target address |
| ADDR_HI | 1 | High byte of target address |
| LEN-1_LO | 1 | `(data_length - 1) & 0xFF` |
| LEN-1_HI | 1 | `(data_length - 1) >> 8` — nonzero only for payloads > 256 bytes |
| HDR_CHK | 1 | `sum(bytes[0..4]) & 0xFF` |
| DATA | N | Payload bytes (max 64 per chunk in normal mode) |
| PAYLOAD_CHK | 1 | `sum(DATA) & 0xFF` |

**Response**: The panel echoes back the 6-byte header. No data is
returned on write.

> **Note**: The upgrade write frame uses a **5-byte header** (two bytes
> for LEN-1 instead of one), unlike the normal programming protocol
> which uses a single LEN-1 byte. This matters only for sub-payloads
> larger than 256 bytes; for 64-byte chunks the high byte is `0x00`
> and the frame is functionally identical.

### 3.2 Standard Read Frame

Used for panel reset polling (step 8):

```
[0xF0] [ADDR_LO] [ADDR_HI] [LEN-1_LO] [LEN-1_HI] [HDR_CHK]
```

Same 6-byte structure as normal protocol reads. Response: echo + data +
checksum byte.

### 3.3 Handshake Frame

Used for session control (entering/exiting programming):

```
[CMD1] [CMD2] [0x00] [0x00] [0x00] [CHK]
```

| Field | Size | Description |
|-------|------|-------------|
| CMD1 | 1 | Handshake command byte 1 |
| CMD2 | 1 | Handshake command byte 2 |
| Padding | 3 | Always `0x00 0x00 0x00` |
| CHK | 1 | `(CMD1 + CMD2) & 0xFF` |

**Response**: Panel echoes back the same 6 bytes.

Known handshake pairs:

| CMD1 | CMD2 | Purpose |
|------|------|---------|
| `0x3C` | `0xC4` | Recovery probe (used during reset polling) |
| `0x3C` | `0x03` | Exit programming mode / session barrier |

### 3.4 Raw Block Transfer Frame (38400 baud)

Used for firmware flash (step 7) and pre-flash EEPROM code (step 5):

**Firmware blocks** (step 7):
```
[128 DATA bytes] [0x00] [END_FLAG]
```

| Field | Size | Description |
|-------|------|-------------|
| DATA | 128 | One flash block |
| Zero | 1 | Always `0x00` |
| END_FLAG | 1 | `0x00` for data blocks, `0x01` for the final end marker |

**Response**: 1 byte — the additive checksum of the 128 DATA bytes.
Verify: `response == sum(DATA) & 0xFF`.

The end marker block is 128 zero bytes + `0x00` + `0x01`. Its response
is `0x01`.

**Pre-flash EEPROM code** (step 5):
```
[RAW DATA bytes, no framing]
```

Sent as a single burst of raw bytes (1326 bytes zero-padded to 2000).
**Response**: 1 byte — the additive checksum of the original
(unpadded) data.

---

## 4. Firmware File Structure

### 4.1 RFH Executable Layout

The official `RFH_Kyo*.exe` update tool is a Delphi PE32 executable
that embeds one or two firmware images at fixed file offsets:

| Model | File offset | Size | Firmware version |
|-------|-------------|------|------------------|
| KYO8 | `0x095FD6` | 57344 (56 KB) | 2.11 |
| KYO32 | `0x0A3FBA` | 57344 (56 KB) | 2.13 |

Extract: seek to the offset and read exactly 57344 bytes.

### 4.2 Firmware Image Memory Map

The raw firmware binary maps directly to HCS08 flash addresses:

```
File offset 0x0000 → Flash address 0x2000
File offset 0xDFFF → Flash address 0xFFFF
```

Conversion: `flash_addr = file_offset + 0x2000`

Sub-payloads extracted from the firmware image (file offsets):

| Payload | Flash address | File offset | Size | Used in step |
|---------|--------------|-------------|------|-------------|
| System files | `0xF780` | `0xD780` | 162 B | 2 |
| EEPROM raw source | `0xE800` | `0xC800` | 1326 B | 5 |
| Constants | `0x6140` | `0x4140` | 1031 B | 9 |
| EEPROM code | `0x6830` | `0x4830` | 1470 B | 10 |
| Vectors | `0x7E70` | `0x5E70` | 390 B | 11 |

---

## 5. Upgrade Sequence

The complete sequence has 15 logical steps. All timing constants were
determined by analyzing the official Bentel `Kyo_Unit.exe` and
`RFH_Kyo*.exe` tools.

### Timing Constants

| Constant | Value |
|----------|-------|
| Inter-chunk delay | 50 ms |
| Post-write delay | 100 ms |
| Post-reconnect delay | 250 ms |
| Write retries | 3 |
| Retry delay | 2000 ms |
| Pre-raw-close sleep | 3000 ms |
| Post-close sleep | 2000 ms |
| Reset wait | 4000 ms |
| Reset poll interval | 500 ms |
| Reset poll max | 30 (abort at attempt 29) |

### Step-by-Step Sequence

```
Steps 1-3: 9600 baud, standard write frames
─────────────────────────────────────────────

Step 1 — Enter programming mode
   Write 1 byte (0x01) to address 0xF00A
   → Panel enters upgrade mode, stops normal operation

Step 2 — Send system files
   Write 162 bytes to address 0xF780 (chunked, 64B per write)
   → System file table transferred to panel RAM

Step 3 — Write programming flag
   Write 1 byte (0x01) to address 0xF00B
   → Panel prepares for baud-rate switch

─────────────────────────────────────────────
Serial close → reopen at 38400 baud (+ 250ms delay)
─────────────────────────────────────────────

Steps 4-7: 38400 baud, raw transfer
─────────────────────────────────────────────

Step 4 — Switch to 38400 baud
   Close serial port, reopen at 38400/8E1

Step 5 — Send pre-flash EEPROM code
   Send 1326 bytes from firmware offset 0xC800, zero-padded to 2000
   bytes, as a single raw burst (no framing).
   Response: 1 byte checksum of the original 1326 bytes.

Step 6 — Serial reconnect
   Sleep 3000ms → close serial → sleep 2000ms → reopen at 38400/8E1

Step 7 — Transfer firmware
   Send the full 56 KB firmware in 128-byte raw blocks.
   Short images are padded to 56 KB with 0xFF (flash erased state).
   Each block: [128 DATA] [0x00] [0x00] → response: 1-byte checksum.
   End marker: [128 × 0x00] [0x00] [0x01] → response: 0x01.
   Total: 448 blocks + 1 end marker.

─────────────────────────────────────────────
Serial close → panel resets → reopen at 9600 baud
─────────────────────────────────────────────

Steps 8-15: 9600 baud, standard frames
─────────────────────────────────────────────

Step 8 — Wait for panel reset
   Close serial, sleep 4000ms, reopen at 9600/8E1, sleep 1000ms.
   Poll: read_data(0x0001, 10) up to 30 times, 500ms apart.
   After attempt 15: try handshake recovery (0x3C,0xC4 then 0x3C,0x03).
   Abort with error at attempt 29.

Step 9 — Transfer constants
   Write 1031 bytes to address 0x6140 (chunked, 64B per write)

Step 10 — Transfer EEPROM code
   Write 1470 bytes to address 0x6830 (chunked, 64B per write)

Step 11 — Transfer interrupt vectors
   Write 390 bytes to address 0x7E70 (chunked, 64B per write)

Step 12 — Write options
   Write 0x00 to 0x7FFF (1 byte)
   Write 0x00 0x25 0xFF to 0x0113 (3 bytes)
   Write 0xF0 to 0x7FFB (1 byte)

Step 13 — Factory parameters trigger
   Sleep 2000ms
   Write 0xFF to 0x8000 (may not echo — panel is resetting)

Step 14 — Exit programming mode
   Handshake: 0x3C, 0x03

Step 15 — Close serial
   Upgrade complete. Panel boots into new firmware.
```

---

## 6. Error Handling

Each write operation retries up to 3 times with a 2-second delay
between retries. If all retries
fail, the upgrade is aborted.

**Critical failure points:**
- Steps 1–3: Recoverable — panel hasn't been modified yet.
- Steps 5–7: **Non-recoverable** — flash is being erased/written.
  Power loss or serial disconnection here will brick the panel.
- Steps 8–13: Partially recoverable — firmware is already written,
  but configuration data may be incomplete.

The raw block transfer (step 7) has no retry mechanism: each block
must succeed on the first attempt. The panel validates each block
with an additive checksum and echoes it back for verification.

---

## 7. Chunked Write Protocol

Steps 2, 9, 10, and 11 transfer multi-byte payloads using the standard
write frame in 64-byte chunks (matching the `data_helper` function in
Kyo_Unit.exe):

```
for each 64-byte chunk:
    send write_frame(base_address + offset, chunk_data)
    wait for 6-byte echo (timeout: 5s, retry: 3×)
    sleep 100ms (post-write delay)
    if not last chunk: sleep 50ms (inter-chunk delay)
```

The last chunk may be shorter than 64 bytes.

---

## 8. Implementation Notes

### ESP32 Considerations

An ESP32 implementation is theoretically possible but involves
significant challenges:

- **RAM**: The 56 KB firmware image must be held in memory (or
  streamed from flash/SPIFFS). ESP8266 does not have enough free
  RAM; ESP32 can handle it.
- **UART reconfiguration**: The baud-rate switch requires
  reconfiguring the UART peripheral (not closing/opening a file
  descriptor). On ESP-IDF: `uart_set_baudrate()`.
- **Exclusive serial access**: During upgrade, the ESPHome polling
  loop must be completely suspended. No other component should
  access the UART.
- **Risk**: A failed upgrade bricks the panel. Consider requiring
  explicit user confirmation before starting, and providing clear
  status feedback at each step.

### Serial Bridge Limitation

Using an ESP as a TCP-to-serial bridge for a PC-based upgrade tool
is complicated by the baud-rate switch at step 4. Standard serial
bridge implementations (e.g., `esphome-stream-server`) use a fixed
baud rate. A custom bridge that accepts baud-rate change commands
would be needed.

---

## 9. Verification Checklist

Before running a firmware upgrade:

- [ ] Confirm panel model matches the firmware file (KYO8 ↔ KYO8, KYO32 ↔ KYO32)
- [ ] Verify firmware file size is exactly 57344 bytes (56 KB)
- [ ] Ensure stable power supply to the panel (use UPS if available)
- [ ] Ensure reliable serial connection (short cable, good contacts)
- [ ] Disable any other serial communication (ESPHome polling, Kyo Unit)
- [ ] Read and save current panel configuration before upgrading
- [ ] Verify firmware file integrity (compare against known hashes if available)

---

## 10. Reference Implementations

| Language | Repository | Notes |
|----------|------------|-------|
| Python | [viperulez/bentel-kyo-python](https://github.com/viperulez/bentel-kyo-python) | Full implementation (`bentel_kyo.firmware.FirmwareUpgrader`), `pip install bentel-kyo` |
| C++ | [`tools/firmware_upgrade.h`](../tools/firmware_upgrade.h) in this repository | Standalone reference header, platform-agnostic |
