 idf_component_register(SRCS "Xaliva_UI_main.c"
							"lcdModule/lcdModule.c" "lcdModule/st7789.c" "lcdModule/st7789_driver.c" "lcdModule/decode_png.c" "lcdModule/pngle.c"
							"spiFlashModule/cmd_flash.c" "spiFlashModule/filesystemModule.c"
							"spiFlashModule/ymodem.c"
							"StateMachine/statemachine.c"
							"NvsHandle/nvs_handle.c"
							"accelModule/accelerometer.c" "accelModule/MXC4XX5XC.c"
							"STM32Communication/stm_uart_comm.c" "STM32Communication/crc32.c"
							"batteryModule/battery.c" "batteryModule/act2861.c"
							"version/version.c"
							"OTA/OTA_update.c"
							"OTA/Sha1.c"
							"BLE/ble_time_sync.c" "BLE/ble_ota.c" "BLE/ble_logxfer.c"
							"T0T10Detect/t0_t10_detect.c"
                    INCLUDE_DIRS ".")
target_link_libraries(${COMPONENT_LIB} PRIVATE idf::bt idf::app_update)
target_compile_options(${COMPONENT_LIB} PRIVATE "-Wno-format")
