/*
 * sha1.h
 *
 *  Created on: 31-Mar-2025
 *      Author: root
 */

#ifndef MAIN_OTA_SHA1_H_
#define MAIN_OTA_SHA1_H_


#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fnmatch.h>
#include "spiFlashModule/filesystemModule.h"
#include "STM32Communication/stm_uart_comm.h"
#include "esp_flash.h"
#include "esp_flash_spi_init.h"
#include "esp_partition.h"
#include "esp_vfs.h"
#include "esp_vfs_fat.h"
#include "esp_system.h"

#define SHA1_BLOCK_SIZE 20  // SHA-1 produces a 160-bit hash (20 bytes)
#define SEND_DATA_SIZE 1024     // Buffer size for reading the file

// SHA-1 constants
#define ROTATE_LEFT(word, bits) (((word) << (bits)) | ((word) >> (32 - (bits))))
#define F1(b, c, d) (((b) & (c)) | (~(b) & (d)))  // f1(b, c, d) for the first 20 words
#define F2(b, c, d) ((b) ^ (c) ^ (d))              // f2(b, c, d) for the next 20 words
#define F3(b, c, d) (((b) & (c)) | ((b) & (d)) | ((c) & (d))) // f3(b, c, d) for the last 20 words

// SHA-1 context structure
typedef struct {
    uint32_t state[5];    // Hash state (H0..H4)
    uint32_t count[2];    // 64-bit bit counter (message length)
    uint8_t buffer[64];   // Data block buffer
} SHA1_CTX;

void Compute_File_SHA1(char *);

/* Incremental API (already implemented in Sha1.c and used internally by
 * Compute_File_SHA1) — exposed here so callers can hash a byte stream that
 * arrives in pieces over time, e.g. BLE OTA chunks, without buffering the
 * whole thing first. */
void SHA1_Init(SHA1_CTX *ctx);
void SHA1_Update(SHA1_CTX *ctx, const uint8_t *data, size_t len);
void SHA1_Final(SHA1_CTX *ctx, uint8_t *digest);



#endif /* MAIN_OTA_SHA1_H_ */
