/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

// --
// The cryptographic functions of the Security Manager (Core Specification,
// Vol 3, Part H, section 2.2), on 128-bit values held most significant
// byte first, as the specification writes them. On the air SMP sends its
// values least significant byte first: BT2_Reverse converts.
// AES-128 is FIPS-197; AES-CMAC is RFC 4493.

#include "bt2_le.h"

// --

static uint8_t SBox[256];
static int	   SBoxReady;

// --

static uint8_t
Times2 ( uint8_t x )
{
	return ( (uint8_t)( ( x << 1 ) ^ ( x & 0x80 ? 0x1b : 0 ) ) );
}

// --

static uint8_t
Rotate ( uint8_t x, int n )
{
	return ( (uint8_t)( ( x << n ) | ( x >> ( 8 - n ) ) ) );
}

// --

// The S-box from its definition (FIPS-197, 5.1.1): the multiplicative
// inverse in GF(2^8), then the affine transformation. 3 generates the
// field's multiplicative group, so walking its powers pairs each element
// with its inverse.
static void
MakeSBox ( void )
{
	uint8_t p = 1;
	uint8_t q = 1;
	uint8_t x;

	do
	{
		p = p ^ Times2 ( p );				// p * 3

		q ^= q << 1;						// q / 3
		q ^= q << 2;
		q ^= q << 4;
		q ^= q & 0x80 ? 0x09 : 0;

		x		 = q ^ Rotate ( q, 1 ) ^ Rotate ( q, 2 ) ^ Rotate ( q, 3 ) ^ Rotate ( q, 4 );
		SBox[p] = x ^ 0x63;
	} while ( p != 1 );

	SBox[0]	  = 0x63;
	SBoxReady = 1;
}

// --

void
BT2_AES128 ( const uint8_t key[16], const uint8_t in[16], uint8_t out[16] )
{
	uint8_t round[16];
	uint8_t state[16];
	uint8_t column[4];
	uint8_t rcon = 1;
	uint8_t t;

	uint32_t r;
	uint32_t i;

	if ( ! SBoxReady )
	{
		MakeSBox ( );
	}

	for ( i = 0; i < 16; i++ )
	{
		round[i] = key[i];
		state[i] = in[i] ^ key[i];
	}

	for ( r = 1; r <= 10; r++ )
	{
		// SubBytes and ShiftRows (state is column-major: byte 4c+r)
		for ( i = 0; i < 16; i++ )
		{
			state[i] = SBox[state[i]];
		}

		t = state[1], state[1] = state[5], state[5] = state[9], state[9] = state[13], state[13] = t;
		t = state[2], state[2] = state[10], state[10] = t;
		t = state[6], state[6] = state[14], state[14] = t;
		t = state[15], state[15] = state[11], state[11] = state[7], state[7] = state[3], state[3] = t;

		// MixColumns, not in the last round
		if ( r < 10 )
		{
			for ( i = 0; i < 16; i += 4 )
			{
				column[0] = state[i];
				column[1] = state[i + 1];
				column[2] = state[i + 2];
				column[3] = state[i + 3];
				t		  = column[0] ^ column[1] ^ column[2] ^ column[3];

				state[i]	 ^= t ^ Times2 ( column[0] ^ column[1] );
				state[i + 1] ^= t ^ Times2 ( column[1] ^ column[2] );
				state[i + 2] ^= t ^ Times2 ( column[2] ^ column[3] );
				state[i + 3] ^= t ^ Times2 ( column[3] ^ column[0] );
			}
		}

		// the next round key (FIPS-197, 5.2)
		round[0] ^= SBox[round[13]] ^ rcon;
		round[1] ^= SBox[round[14]];
		round[2] ^= SBox[round[15]];
		round[3] ^= SBox[round[12]];

		for ( i = 4; i < 16; i++ )
		{
			round[i] ^= round[i - 4];
		}

		rcon = Times2 ( rcon );

		for ( i = 0; i < 16; i++ )
		{
			state[i] ^= round[i];
		}
	}

	for ( i = 0; i < 16; i++ )
	{
		out[i] = state[i];
	}
}

// --

// Doubling in GF(2^128) for the CMAC subkeys (RFC 4493, 2.3).
static void
Double ( const uint8_t in[16], uint8_t out[16] )
{
	uint8_t	 carry = in[0] & 0x80;
	uint32_t i;

	for ( i = 0; i < 15; i++ )
	{
		out[i] = (uint8_t)( ( in[i] << 1 ) | ( in[i + 1] >> 7 ) );
	}

	out[15] = (uint8_t)( ( in[15] << 1 ) ^ ( carry ? 0x87 : 0 ) );
}

// --

void
BT2_AESCMAC ( const uint8_t key[16], const uint8_t * message, uint32_t length, uint8_t mac[16] )
{
	static const uint8_t zero[16] = { 0 };
	uint8_t				 l[16];
	uint8_t				 k1[16];
	uint8_t				 k2[16];
	uint8_t				 x[16];
	uint8_t				 block[16];

	uint32_t blocks;
	uint32_t n;
	uint32_t i;
	uint32_t last;

	BT2_AES128 ( key, zero, l );
	Double ( l, k1 );
	Double ( k1, k2 );

	blocks = length ? ( length + 15 ) / 16 : 1;
	last   = length - ( blocks - 1 ) * 16;	// bytes in the last block, 0 to 16

	for ( i = 0; i < 16; i++ )
	{
		x[i] = 0;
	}

	for ( n = 0; n < blocks; n++ )
	{
		for ( i = 0; i < 16; i++ )
		{
			if ( n + 1 < blocks )
			{
				block[i] = message[16 * n + i];
			}
			else if ( last == 16 )
			{
				block[i] = message[16 * n + i] ^ k1[i];
			}
			else
			{
				block[i] = ( i < last ? message[16 * n + i] : i == last ? 0x80 : 0 ) ^ k2[i];
			}

			block[i] ^= x[i];
		}

		BT2_AES128 ( key, block, x );
	}

	for ( i = 0; i < 16; i++ )
	{
		mac[i] = x[i];
	}
}

// --

void
BT2_Reverse ( uint8_t * out, const uint8_t * in, uint32_t length )
{
	uint32_t i;

	for ( i = 0; i < length; i++ )
	{
		out[i] = in[length - 1 - i];
	}
}

// --

// c1, the confirm value of legacy pairing (Vol 3 Part H, 2.2.3). preq and
// pres are the 7-byte pairing request and response, ia and ra the
// initiator's and responder's addresses, all most significant byte first.
void
BT2_SMPc1 ( const uint8_t k[16], const uint8_t r[16], const uint8_t preq[7], const uint8_t pres[7], uint8_t iat,
			const uint8_t ia[6], uint8_t rat, const uint8_t ra[6], uint8_t out[16] )
{
	uint8_t p1[16];
	uint8_t p2[16];
	uint8_t t[16];

	uint32_t i;

	// p1 = pres || preq || rat' || iat'
	for ( i = 0; i < 7; i++ )
	{
		p1[i]	  = pres[i];
		p1[7 + i] = preq[i];
	}

	p1[14] = rat & 1;
	p1[15] = iat & 1;

	// p2 = 32 zero bits || ia || ra
	for ( i = 0; i < 4; i++ )
	{
		p2[i] = 0;
	}

	for ( i = 0; i < 6; i++ )
	{
		p2[4 + i]  = ia[i];
		p2[10 + i] = ra[i];
	}

	for ( i = 0; i < 16; i++ )
	{
		t[i] = r[i] ^ p1[i];
	}

	BT2_AES128 ( k, t, t );

	for ( i = 0; i < 16; i++ )
	{
		t[i] ^= p2[i];
	}

	BT2_AES128 ( k, t, out );
}

// --

// s1, the short-term key of legacy pairing (Vol 3 Part H, 2.2.4): the
// low halves of r1 and r2, encrypted with k.
void
BT2_SMPs1 ( const uint8_t k[16], const uint8_t r1[16], const uint8_t r2[16], uint8_t out[16] )
{
	uint8_t	 r[16];
	uint32_t i;

	for ( i = 0; i < 8; i++ )
	{
		r[i]	 = r1[8 + i];
		r[8 + i] = r2[8 + i];
	}

	BT2_AES128 ( k, r, out );
}

// --

// f4, the confirm value of Secure Connections (Vol 3 Part H, 2.2.6):
// AES-CMAC with key x over u || v || z. u and v are 256-bit public key X
// coordinates.
void
BT2_SMPf4 ( const uint8_t u[32], const uint8_t v[32], const uint8_t x[16], uint8_t z, uint8_t out[16] )
{
	uint8_t	 m[65];
	uint32_t i;

	for ( i = 0; i < 32; i++ )
	{
		m[i]	  = u[i];
		m[32 + i] = v[i];
	}

	m[64] = z;

	BT2_AESCMAC ( x, m, sizeof ( m ), out );
}

// --

// f5, the MacKey and LTK of Secure Connections (Vol 3 Part H, 2.2.7).
// w is the 256-bit DH key, n1 and n2 the nonces, a1 and a2 the 56-bit
// addresses (type byte, then the address).
void
BT2_SMPf5 ( const uint8_t w[32], const uint8_t n1[16], const uint8_t n2[16], const uint8_t a1[7], const uint8_t a2[7],
			uint8_t mackey[16], uint8_t ltk[16] )
{
	static const uint8_t salt[16] = { 0x6c, 0x88, 0x83, 0x91, 0xaa, 0xf5, 0xa5, 0x38,
									  0x60, 0x37, 0x0b, 0xdb, 0x5a, 0x60, 0x83, 0xbe };
	uint8_t				 t[16];
	uint8_t				 m[53];

	uint32_t i;

	BT2_AESCMAC ( salt, w, 32, t );

	// counter || keyID "btle" || n1 || n2 || a1 || a2 || length 256
	m[1] = 0x62;
	m[2] = 0x74;
	m[3] = 0x6c;
	m[4] = 0x65;

	for ( i = 0; i < 16; i++ )
	{
		m[5 + i]  = n1[i];
		m[21 + i] = n2[i];
	}

	for ( i = 0; i < 7; i++ )
	{
		m[37 + i] = a1[i];
		m[44 + i] = a2[i];
	}

	m[51] = 0x01;
	m[52] = 0x00;

	m[0] = 0;
	BT2_AESCMAC ( t, m, sizeof ( m ), mackey );

	m[0] = 1;
	BT2_AESCMAC ( t, m, sizeof ( m ), ltk );
}

// --

// f6, the DHKey check of Secure Connections (Vol 3 Part H, 2.2.8).
void
BT2_SMPf6 ( const uint8_t w[16], const uint8_t n1[16], const uint8_t n2[16], const uint8_t r[16], const uint8_t iocap[3],
			const uint8_t a1[7], const uint8_t a2[7], uint8_t out[16] )
{
	uint8_t	 m[65];
	uint32_t i;

	for ( i = 0; i < 16; i++ )
	{
		m[i]	  = n1[i];
		m[16 + i] = n2[i];
		m[32 + i] = r[i];
	}

	for ( i = 0; i < 3; i++ )
	{
		m[48 + i] = iocap[i];
	}

	for ( i = 0; i < 7; i++ )
	{
		m[51 + i] = a1[i];
		m[58 + i] = a2[i];
	}

	BT2_AESCMAC ( w, m, sizeof ( m ), out );
}

// --

// g2, the six-digit number for numeric comparison (Vol 3 Part H, 2.2.9).
uint32_t
BT2_SMPg2 ( const uint8_t u[32], const uint8_t v[32], const uint8_t x[16], const uint8_t y[16] )
{
	uint8_t	 m[80];
	uint8_t	 mac[16];
	uint32_t i;

	for ( i = 0; i < 32; i++ )
	{
		m[i]	  = u[i];
		m[32 + i] = v[i];
	}

	for ( i = 0; i < 16; i++ )
	{
		m[64 + i] = y[i];
	}

	BT2_AESCMAC ( x, m, sizeof ( m ), mac );

	return ( ( (uint32_t)mac[12] << 24 ) | ( (uint32_t)mac[13] << 16 ) | ( (uint32_t)mac[14] << 8 ) | mac[15] );
}

// --
