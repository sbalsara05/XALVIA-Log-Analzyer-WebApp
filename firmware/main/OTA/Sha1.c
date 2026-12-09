/**
 * @file Sha1.c
 * @brief Software implementation of SHA-1 hashing and file hash computation
 *
 * This module provides SHA-1 initialization, update, finalization,
 * and file-based SHA-1 hash calculation used for firmware verification.
 */
#include "sha1.h"
extern uint8_t ESP32_SHA1_KEY[20];
extern uint8_t ESP32_RESTORE_KEY[20];

/**
 * @brief Initialize SHA-1 context
 *
 * Sets initial hash values and resets bit counters.
 *
 * @param ctx Pointer to SHA1 context structure
 */
void SHA1_Init(SHA1_CTX *ctx) {
    ctx->state[0] = 0x67452301;
    ctx->state[1] = 0xEFCDAB89;
    ctx->state[2] = 0x98BADCFE;
    ctx->state[3] = 0x10325476;
    ctx->state[4] = 0xC3D2E1F0;
    ctx->count[0] = 0;
    ctx->count[1] = 0;
}

/**
 * @brief Perform SHA-1 block transformation
 *
 * Processes a single 512-bit block and updates the hash state.
 *
 * @param ctx  Pointer to SHA1 context
 * @param data Pointer to 64-byte input block
 */
void SHA1_Transform(SHA1_CTX *ctx, const uint8_t *data) {
    uint32_t a, b, c, d, e, t, W[80];
    int i;

    // Prepare message schedule (W[0..15] are the 16 words of the block)
    for (i = 0; i < 16; i++) {
        W[i] = (data[i * 4] << 24) | (data[i * 4 + 1] << 16) | (data[i * 4 + 2] << 8) | (data[i * 4 + 3]);
    }

    // Extend the message schedule to 80 words
    for (i = 16; i < 80; i++) {
        W[i] = ROTATE_LEFT(W[i - 3] ^ W[i - 8] ^ W[i - 14] ^ W[i - 16], 1);
    }

    // Initialize working variables
    a = ctx->state[0];
    b = ctx->state[1];
    c = ctx->state[2];
    d = ctx->state[3];
    e = ctx->state[4];

    // Main loop (80 rounds)
    for (i = 0; i < 80; i++) {
        if (i < 20) {
            t = ROTATE_LEFT(a, 5) + F1(b, c, d) + e + W[i] + 0x5A827999;
        } else if (i < 40) {
            t = ROTATE_LEFT(a, 5) + F2(b, c, d) + e + W[i] + 0x6ED9EBA1;
        } else if (i < 60) {
            t = ROTATE_LEFT(a, 5) + F3(b, c, d) + e + W[i] + 0x8F1BBCDC;
        } else {
            t = ROTATE_LEFT(a, 5) + F2(b, c, d) + e + W[i] + 0xCA62C1D6;
        }

        e = d;
        d = c;
        c = ROTATE_LEFT(b, 30);
        b = a;
        a = t;
    }

    // Update the hash state with the intermediate values
    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
    ctx->state[4] += e;
}

/**
 * @brief Update SHA-1 context with new input data
 *
 * Processes incoming data in chunks and updates hash state.
 *
 * @param ctx  Pointer to SHA1 context
 * @param data Input data buffer
 * @param len  Length of input data in bytes
 */
void SHA1_Update(SHA1_CTX *ctx, const uint8_t *data, size_t len) {
    size_t i, j;
    j = (ctx->count[0] >> 3) & 63;  // Position of the next byte to be written in the buffer

    // Update number of bits
    if ((ctx->count[0] += (len << 3)) < (len << 3)) {
        ctx->count[1]++;
    }
    ctx->count[1] += (len >> 29);

    // Process the message in 64-byte blocks
    for (i = 0; i < len; i++) {
        ctx->buffer[j++] = data[i];
        if (j == 64) {
            SHA1_Transform(ctx, ctx->buffer);
            j = 0;
        }
    }
}

/**
 * @brief Finalize SHA-1 hash computation
 *
 * Pads the message, appends length, and produces final digest.
 *
 * @param ctx    Pointer to SHA1 context
 * @param digest Output buffer (20 bytes)
 */
void SHA1_Final(SHA1_CTX *ctx, uint8_t *digest) {
    uint32_t i;
    uint8_t finalcount[8];

    // Save the number of bits
    for (i = 0; i < 8; i++) {
        finalcount[i] = (uint8_t)((ctx->count[(i >= 4 ? 0 : 1)] >> ((3 - (i & 3)) * 8)) & 255);
    }

    // Padding with a single 1 bit, followed by necessary 0 bits
    SHA1_Update(ctx, (uint8_t *)"\x80", 1);
    while ((ctx->count[0] & 504) != 448) {
        SHA1_Update(ctx, (uint8_t *)"\0", 1);
    }

    // Append the length of the message
    SHA1_Update(ctx, finalcount, 8);

    // Return the final hash value
    for (i = 0; i < SHA1_BLOCK_SIZE; i++) {
        digest[i] = (uint8_t)((ctx->state[i >> 2] >> ((3 - (i & 3)) * 8)) & 255);
    }
}

/**
 * @brief Compute SHA-1 hash of a file
 *
 * Reads the specified file in chunks, computes its SHA-1 hash,
 * and stores the result for firmware verification.
 *
 * @param filename Path of the file to hash
 */
void Compute_File_SHA1(char* filename) {
	FILE *fp=NULL;

	uint8_t buffer[SEND_DATA_SIZE]={0};
	int32_t bytesRead=0,totalbytes=0;
    SHA1_CTX sha1Ctx={0};
    uint8_t sha1Digest[SHA1_BLOCK_SIZE]={0};

    // Open the file
    fp = fopen(filename, "rb");
    if (fp == 0) {
        printf("Error opening file\n");
        return;
    }
    // Initialize SHA-1 context
    SHA1_Init(&sha1Ctx);

    // Read the file in chunks and update SHA-1 hash
    while((bytesRead=fread(buffer, 1, sizeof(buffer),fp))!=0)
    {
       SHA1_Update(&sha1Ctx, buffer, bytesRead);
       totalbytes=bytesRead+totalbytes;
    }
    fclose(fp);

    printf("bytesread=%d\n",totalbytes);

    SHA1_Final(&sha1Ctx, sha1Digest);

    // Print the resulting SHA-1 hash
    printf("SHA-1 Hash of the file: ");

    for (int i = 0; i < SHA1_BLOCK_SIZE; i++) {
    	printf("%02x", sha1Digest[i]);
    }
    if(strstr(filename,"STM32_Update"))
    {
    	memcpy(ESP32_SHA1_KEY,sha1Digest,20);
    }
    else
    {
    	memcpy(ESP32_RESTORE_KEY,sha1Digest,20);
    }
    printf("\n");

}



