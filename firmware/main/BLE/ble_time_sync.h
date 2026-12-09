/*
 * ble_time_sync.h
 *
 * NimBLE GATT server for receiving time-sync writes from Android app.
 * Service  UUID : 0xFFA0
 * Char UUID     : 0xFFA1  (WRITE, no response)
 * Payload       : 8 bytes  [weekday, month, mday, year_offset, hours, minutes, seconds, 0]
 *                 Same format as the STM32 CMD_SET_TIME payload.
 */

#ifndef MAIN_BLE_BLE_TIME_SYNC_H_
#define MAIN_BLE_BLE_TIME_SYNC_H_

/**
 * @brief Initialise the NimBLE host and register the GATT time-sync service.
 *
 * Call once from system_init(), before any task that needs BLE.
 * Internally spawns the NimBLE host FreeRTOS task.
 */
void ble_time_sync_init(void);

/**
 * @brief Start BLE advertising as "RICOVR Xaliva".
 *
 * Call when the BLE pairing screen becomes visible (dateTimeBLE execute_once).
 */
void ble_time_sync_start_adv(void);

/**
 * @brief Stop BLE advertising and fully shut down the NimBLE stack.
 *
 * Call on every return path of dateTimeBLE().
 */
void ble_time_sync_stop_adv(void);

/**
 * @brief Returns true if a BLE central is currently connected.
 */
bool ble_time_sync_is_connected(void);

/**
 * @brief Retrieve the time payload received over BLE.
 *
 * Call from the UI task after event_flags.ble_time_received is set.
 * Returns true and copies 8 bytes into out[] if a payload is waiting.
 * Returns false if no payload has been received since last call.
 */
bool ble_time_sync_get_payload(uint8_t out[8]);

#endif /* MAIN_BLE_BLE_TIME_SYNC_H_ */
