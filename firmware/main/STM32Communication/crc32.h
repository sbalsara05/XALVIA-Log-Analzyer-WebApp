/*
 * crc32.h
 *
 *  Created on: 02-Apr-2024
 *      Author: root
 */

#ifndef MAIN_STM32COMMUNICATION_CRC32_H_
#define MAIN_STM32COMMUNICATION_CRC32_H_


#include <stdint.h>

/**
 * Calculate CRC sum on block of data.
 *
 * @param data Pointer to block of data.
 * @param bytes Length of data in bytes;
 * @param crc Initial value. If block is split into multiple segments,
 * previous CRC is used as initial.
 *
 * @return calculated CRC.
 */
uint32_t updateCrc32(uint8_t const *data, unsigned bytes, uint32_t crc) ;

/**
 * Calculate CRC sum on block of data.
 *
 * @param data Pointer to block of data.
 * @param bytes Length of data in bytes;
 *
 * @return calculated CRC of the bytes data[0..bytes-1]. */
uint32_t crc32(uint8_t const *data, unsigned bytes) ;



#endif /* MAIN_STM32COMMUNICATION_CRC32_H_ */
