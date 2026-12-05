#pragma once
#include <stdint.h>

#define QR_MAX 57 // version 10

// Encodes text as a QR code (byte mode, error correction level M, version 1-10).
// Fills mod[y * QR_MAX + x] with 1 for dark modules. Returns the side length, or 0 if too long.
int qr_encode(const char *text, uint8_t *mod);
