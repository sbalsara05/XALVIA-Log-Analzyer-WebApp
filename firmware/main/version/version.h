/*
 * version.h
 *
 *  Created on: 22-Apr-2024
 *      Author: root
 */

#ifndef MAIN_VERSION_VERSION_H_
#define MAIN_VERSION_VERSION_H_

/* Single source of truth for the firmware name shown on the Firmware
 * Version screen (lcdModule.c draws it in three places) and printed on the
 * CLI at bootup (get_version()). Bump ONLY here for new releases. */
#define FW_NAME "Xaliva_UI_rev2.1_v012"


void adc_init(void);

void adc_deinit(void);

void adc_read_raw(int *adc_raw);

char* get_hw_version( int  *adc_raw);

void get_version();

#endif /* MAIN_VERSION_VERSION_H_ */
