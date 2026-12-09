# Xaliva UI Application

## Version V009
**Release Date:** September 23, 2026

### Overview
This release is built on Xaliva Rev 2.0; it adds the T0/T10 calculation algorithm and updates the battery life lookup table, among other updates
 
### T0 Algorithm Implementation
   The implementation is based on the algorithm explained in:  https://github.com/Ricovr-Org/host_sw/blob/master/Post%20Processing/method_review.md

### Battery Lookup Table
	THe lookup table has been updated to correlate the battery voltage with remaining W-H in both USB plugged in and out states


### Other Updates

	- Added the command nvs_erase for erasing NVS from the Xaliva UI Utility 
	- Added the device log type "Firmware Information", OPCODE 0x0A to record the ESP32 and STM32 and bootup and after a firmware update
	- Changed the test log file name format to : <deviceID_yyyymmdd_hhmmss_testID>

### Addressed bugs
	- Erroneous time setting screen being displayed occasionally 
	- Images disappearing from the display after BLE time update/Firmware check
	- Misaligned texts

