/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

#ifndef BT2_LE_H
#define BT2_LE_H

// --
// Low Energy: the Security Manager's cryptography (SMPCrypto.c).
// 128-bit values are most significant byte first, as the Core
// Specification writes them; SMP sends them the other way round.

#include <stdint.h>

// --

void BT2_AES128( const uint8_t key[16], const uint8_t in[16], uint8_t out[16] );
void BT2_AESCMAC( const uint8_t key[16], const uint8_t *message, uint32_t length, uint8_t mac[16] );
void BT2_Reverse( uint8_t *out, const uint8_t *in, uint32_t length );

void BT2_SMPc1( const uint8_t k[16], const uint8_t r[16], const uint8_t preq[7], const uint8_t pres[7], uint8_t iat,
	const uint8_t ia[6], uint8_t rat, const uint8_t ra[6], uint8_t out[16] );
void BT2_SMPs1( const uint8_t k[16], const uint8_t r1[16], const uint8_t r2[16], uint8_t out[16] );
void BT2_SMPf4( const uint8_t u[32], const uint8_t v[32], const uint8_t x[16], uint8_t z, uint8_t out[16] );
void BT2_SMPf5( const uint8_t w[32], const uint8_t n1[16], const uint8_t n2[16], const uint8_t a1[7],
	const uint8_t a2[7], uint8_t mackey[16], uint8_t ltk[16] );
void BT2_SMPf6( const uint8_t w[16], const uint8_t n1[16], const uint8_t n2[16], const uint8_t r[16],
	const uint8_t iocap[3], const uint8_t a1[7], const uint8_t a2[7], uint8_t out[16] );
uint32_t BT2_SMPg2( const uint8_t u[32], const uint8_t v[32], const uint8_t x[16], const uint8_t y[16] );

#endif
