#include <stdint.h>
#include <stdbool.h>
#ifndef ESP_XALIVA_FW_MAIN_CMD_BATTERY_H_
#define ESP_XALIVA_FW_MAIN_CMD_BATTERY_H_
extern uint8_t battery_per;
extern float Input_Voltage ;
extern volatile bool Battery_CHG;
/* True once battery_init() has confirmed the ACT2861 battery-controller IC responds on I2C.
 * Stays false on hardware where only a bare USB-UART programming connector is attached
 * (no battery-controller circuit present), so callers can skip battery reads/shutdown
 * logic instead of hanging on an absent I2C device. */
extern volatile bool Battery_Controller_Present;
void Read_FaultRegister_1();
void Read_FaultRegister_2();

void read_fastchargecurrent(void);

void write_fastchargecurrent(void);

void Output_BatteryCurrent(void);

void Output_BatteryVoltage(void);

void Input_ChargingVoltage(void);

void Input_chargingCurrent(void);

void battery_voltage(void);

void Battery_state(void);

void register_battery(void);

void battery_fault(void);

void register_batteryCurrent(void);

int battery_init(void);

void battery_deinit(void);

void register_battery_read_test(void);

void register_battery_write_test(void);

int battery_test_read_system_parameters(void);

void battery_shipm_gpio_high(void);

void battery_shipm_gpio_low(void);

extern int8_t ACT2861_Read_Battery_Regulation_Voltage_1(uint8_t *data);

#endif /* ESP_XALIVA_FW_MAIN_CMD_BATTERY_H_ */
