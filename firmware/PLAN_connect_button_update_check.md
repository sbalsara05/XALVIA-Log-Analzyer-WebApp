# Plan: Unified 'Connect' Button + Update-Check (Skip-If-Up-To-Date) Flow

Target version: `Xaliva_UI_rev2_v008`. No code has been modified yet — this is the plan only.

---

## 1. How the app learns what the device wants (time sync vs firmware update)

No new mechanism is needed. The device already tells the app which operation it wants:

- The **Time & Date > Update Via Bluetooth** screen brings up *only* the time-sync GATT service (0xFFA0) and advertises its UUID.
- The **Firmware Update > Update Via Bluetooth** screen brings up *only* the OTA GATT service (0xFFB0) and advertises its UUID.

The two BLE stacks are mutually exclusive (`ble_time_sync.c` / `ble_ota.c` each own the controller). So after the single **Connect** button scans and connects, the app inspects the discovered services: 0xFFA0 present → time-sync mode; 0xFFB0 present → firmware-update mode. This satisfies "device sends information indicating which operation is requested" with zero firmware protocol changes — the info is in the advertisement + GATT table.

(Alternative, if you want an explicit byte sent post-connect: add a readable "mode" characteristic. Not planned unless you prefer it.)

## 2. Android app changes (`XalivaTimeSync/MainActivity.kt`)

1. **Single 'Connect' button** replaces `btnSyncTime` + `btnUpdateFirmware`. Status text becomes "Press CONNECT".
2. `onConnectClicked()`: scan for "RICOVR Xaliva" → connect → discover services → branch:
   - **Time service found** → existing time-sync path unchanged (build payload, write to 0xFFA1, disconnect).
   - **OTA service found** → enter OTA mode: enable status notifications, request MTU, then **download both binaries from Drive and compute their SHA-1s** (moved from button-press time to after mode detection, since the app no longer knows the mode up front). Connection stays alive during download; the device shows "Checking for updates…" meanwhile.
3. **Update-check handshake** (new, see §3 protocol):
   - Send `CHECK(STM32, size, sha1)` → wait for device verdict.
   - If device says **update needed** → run the existing STM32 leg exactly as today (`beginStm32Leg`), then continue.
   - If **up to date** → skip the STM32 leg.
   - Repeat for ESP32: `CHECK(ESP32, size, sha1)` → send leg only on mismatch.
   - Both up to date → disconnect; status "Firmware is up to date".
4. User-visible strings: "STM32" → **"Core Firmware"**, "Xaliva"/"ESP32" → **"UI Firmware"** (matching the device display renames).
5. Everything else (flow control window, gap rewind, pacing, error handling) unchanged.

## 3. BLE OTA protocol extension (`main/BLE/ble_ota.c/.h`)

New control opcode on 0xFFB1, same 26-byte layout as START:

- `OTA_OP_CHECK = 0x03` : `[opcode][target][size:4 LE][sha1:20]`

New status-notify phases on 0xFFB3 (existing 8-byte format, phase byte):

- `BLE_OTA_PHASE_CHECKING = 6` — sent immediately on receiving CHECK (lets the app show progress).
- `BLE_OTA_PHASE_UP_TO_DATE = 7` — hashes match; app skips this target's leg.
- `BLE_OTA_PHASE_UPDATE_NEEDED = 8` — mismatch; app starts this target's leg.
- Check failure (e.g. STM32 verify timeout) reuses `PHASE_ERROR` with the existing error codes. App may fall back to "proceed with update" or abort — plan: **abort with error message** (a non-responsive STM32 would fail the update anyway).

Handled on the writer task (`ble_ota_task`) like START/DATA — it already runs STM32 UART work safely.

## 4. Hash determination on the device (`main/OTA/OTA_update.c`)

**STM32 (F2 command):** new `STM32_check_key(uint32_t size, const uint8_t sha1[20])`, extracted from the existing `STM32_Verify_update()` pattern:

- `stm32_bootloadermode()` → send `CMD_Application_Code_verify` (0xF2) with the **app-provided size** (not local file size — the device may not even hold the new bin yet) → wait for `STM32_SHA1_KEY` → `stm32_appmode()`.
- Compare returned key against the **app-provided** sha1 (today's code compares against locally-computed `ESP32_SHA1_KEY`; the check path compares against the server binary's hash instead).
- Size semantics are correct by construction: STM32 hashes `size` bytes of its flash; if the server image differs in content or length, the keys can't match.

**ESP32 (local SHA-1):** new `esp32_check_running_image(uint32_t size, const uint8_t sha1[20])`:

- `esp_ota_get_running_partition()` → `esp_partition_read()` in 4 KB chunks over the first `size` bytes → `SHA1_Init/Update/Final` (existing `Sha1.c`).
- Valid because the flashed partition contents are byte-identical to the served `.bin` for its full length (the appended image checksum/SHA-256 is part of the .bin and gets flashed too).
- Guard: `size > partition->size` → report mismatch (update needed) rather than error.

## 5. Device UI changes (`main/lcdModule/lcdModule.c`, `firmwareBLE()`)

State machine gains a "checking" stage between connect and receive:

1. On connect (state 0 → 1): draw **`/fatfs/ble_connected.png`** with **"Bluetooth Connected"** (bold) and **"Checking for updates..."** (regular) — replaces the current immediate "Firmware is Updating" header.
2. New phase handling:
   - `PHASE_CHECKING` → keep the checking screen.
   - `PHASE_UP_TO_DATE`, target=STM32 → **`/fatfs/fw_uptodate.png`** + **"Core Firmware is Up To Date"**; hold ~2 s, then back to "Checking for updates..." (ESP32 check follows).
   - `PHASE_UP_TO_DATE`, target=ESP32 → `fw_uptodate.png` + **"UI Firmware is Up To Date"**. If the STM32 leg was also skipped, show it, then return to the menu after OK/timeout (app disconnects).
   - `PHASE_UPDATE_NEEDED` → fall through to the existing receiving/progress screens.
3. **Display-string renames** (device display only, CLI logs may keep technical names):
   - "Updating STM32 Firmware" → "Updating Core Firmware"
   - "Updating Xaliva Firmware" → "Updating UI Firmware"
   - "Flashing STM32 Firmware" → "Flashing Core Firmware"
   - "STM32 Updated - Continuing..." → "Core Firmware Updated..."
   - Error msgs: "STM32 Not Responding" → "Core Firmware Not Responding", "STM32 Flash Error" → "Core Firmware Flash Error", "Xaliva Flash Error" → "UI Firmware Flash Error", etc.
4. Timeouts: checking stage is covered by the existing 90 s stall / 600 s absolute timers (phase changes count as progress). The STM32 bootloader round-trip and the app's mid-connection download both fit comfortably.

## 6. CLI output changes

1. **Bootup firmware name:** the string shown on the Firmware Version screen (`"Xaliva_UI_rev2_v007"`) is hardcoded in **three** places in `lcdModule.c`. Consolidate into one define, e.g. `version.h`: `#define FW_NAME "Xaliva_UI_rev2_v008"`; use it in all three screen draws and print it at bootup from `get_version()` (next to the existing `Firmware Version: %d.%d` line). Single source of truth — future bumps touch one line.
2. **Suppress gap messages:** remove/comment the `printf("BLE_OTA: gap detected...")` in `ble_ota_handle_data()`. The debounced resend-notify logic stays untouched (it is the recovery mechanism); only the log line goes. Optionally keep one summary line per stall (first gap only) — planned: fully silent, per your request.
3. **Print all 4 hash keys** during the update check, e.g.:
   ```
   FW_CHECK: Core   (device) = fdaebf65...
   FW_CHECK: Core   (server) = fdaebf65...  -> match, skipping
   FW_CHECK: UI     (device) = 1a2b3c4d...
   FW_CHECK: UI     (server) = 9e8f7a6b...  -> mismatch, updating
   ```
   Interpreting "all 4 binaries" as: STM32-on-device, STM32-server, ESP32-running, ESP32-server. (If you instead meant factory + update files, say so.)

## 7. Prerequisite asset

- **`ble_connected.png` does not exist yet** — it must be created (same style/size class as `bt_pair.png`) and uploaded to the device FATFS (`/fatfs/ble_connected.png`) the same way the other UI PNGs were provisioned. `fw_uptodate.png` already exists on the device (used by the from-device update flow).

## 8. Edge cases covered by the design

- One target up to date, the other not → up-to-date splash (~2 s) then normal update for the other.
- Both up to date → two splash messages, app disconnects, device returns to menu; no reboot.
- STM32 check timeout → error screen, no blind update.
- Server bin larger than ESP32 OTA partition → treated as mismatch at check, then caught by the existing `esp32_ota_begin_update()` size guard.
- Mid-check disconnect → existing abort-on-disconnect path already cleans up.

## 9. Implementation order

1. `ble_ota.c/.h`: CHECK opcode + new phases + writer-task handler.
2. `OTA_update.c/.h`: `STM32_check_key()`, `esp32_check_running_image()`, 4-hash CLI prints.
3. `lcdModule.c`: `firmwareBLE()` checking stage, new screens, Core/UI renames, `FW_NAME` define usage.
4. `version.h/.c`: `FW_NAME` + bootup print; gap-log removal in `ble_ota.c`.
5. Android `MainActivity.kt`: single Connect button, mode detection, deferred download, CHECK handshake, string renames.
6. Version bump to `Xaliva_UI_rev2_v008`; rebuild; end-to-end test matrix: time sync / both-up-to-date / STM32-only / ESP32-only / both-need-update / STM32 unresponsive.

## Open questions

1. "All 4 binaries" = {Core device, Core server, UI device, UI server}? (assumed yes)
2. Should the *app's* status text also say Core/UI Firmware? (assumed yes)
3. On STM32 check timeout: abort with error (planned) or proceed with blind update?
4. Who supplies `ble_connected.png`, and does it need to match an existing design asset?
