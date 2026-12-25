/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

// --
// The Security Manager as initiator, LE legacy pairing (Core Specification
// Vol 3 Part H, 2.3 and 3): bt2 says it can only display, so a keyboard
// gets Passkey Entry (bt2 shows six digits, the keyboard types them) and
// anything without input gets Just Works. The peripheral then hands over
// its long-term key, which bt2 keeps to encrypt later connections.

#include "bt2_smp.h"

// --

#define SMP_PAIRING_REQUEST	  0x01
#define SMP_PAIRING_RESPONSE  0x02
#define SMP_PAIRING_CONFIRM	  0x03
#define SMP_PAIRING_RANDOM	  0x04
#define SMP_PAIRING_FAILED	  0x05
#define SMP_ENCRYPTION_INFO	  0x06
#define SMP_CENTRAL_ID		  0x07
#define SMP_IDENTITY_INFO	  0x08
#define SMP_IDENTITY_ADDRESS  0x09
#define SMP_SIGNING_INFO	  0x0a
#define SMP_SECURITY_REQUEST  0x0b

#define IO_DISPLAY_ONLY		  0x00
#define IO_DISPLAY_YES_NO	  0x01
#define IO_KEYBOARD_ONLY	  0x02
#define IO_NO_INPUT_OUTPUT	  0x03
#define IO_KEYBOARD_DISPLAY	  0x04

#define AUTH_BONDING		  0x01
#define AUTH_MITM			  0x04

#define KEY_ENC				  0x01
#define KEY_ID				  0x02

#define FAIL_CONFIRM		  0x04
#define FAIL_UNSPECIFIED	  0x08

#define RECEIVE_TRIES		  30

// --

static void
Copy ( uint8_t * to, const uint8_t * from, uint32_t length )
{
	while ( length-- )
	{
		*to++ = *from++;
	}
}

// --

static int
Same ( const uint8_t * a, const uint8_t * b, uint32_t length )
{
	uint8_t difference = 0;

	while ( length-- )
	{
		difference |= *a++ ^ *b++;
	}

	return ( ! difference );
}

// --

// The next SMP PDU of the given code; Pairing Failed ends the wait.
static int32_t
Expect ( struct BTSMPPeer * peer, uint8_t code, uint8_t * pdu, uint32_t * length )
{
	uint32_t tries;
	int32_t	 result;

	for ( tries = 0; tries < RECEIVE_TRIES; tries++ )
	{
		result = peer->Receive ( peer->Context, pdu, length );

		if ( result )
		{
			return ( result );
		}

		if ( ( *length >= 2 ) && ( pdu[0] == SMP_PAIRING_FAILED ) )
		{
			peer->Reason = pdu[1];

			return ( BT_SMP_FAILED );
		}

		if ( ( *length >= 1 ) && ( pdu[0] == code ) )
		{
			return ( BT_HCI_OK );
		}
	}

	return ( BT_HCI_INVALID_REPLY );
}

// --

static int32_t
Fail ( struct BTSMPPeer * peer, uint8_t reason )
{
	uint8_t pdu[2] = { SMP_PAIRING_FAILED, reason };

	peer->Send ( peer->Context, pdu, 2 );
	peer->Reason = reason;

	return ( BT_SMP_FAILED );
}

// --

static int32_t
Random16 ( struct BTSMPPeer * peer, uint8_t out[16] )
{
	int32_t result = peer->Random ( peer->Context, out );

	return ( result ? result : peer->Random ( peer->Context, out + 8 ) );
}

// --

// Legacy pairing methods (Vol 3 Part H, 2.3.5.1, table 2.8) with bt2 as
// DisplayOnly initiator: the responder types the passkey when it has a
// keyboard and either side wants protection against a man in the middle.
static int
UsesPasskey ( uint8_t ourAuth, uint8_t peerIO, uint8_t peerAuth )
{
	if ( ! ( ( ourAuth | peerAuth ) & AUTH_MITM ) )
	{
		return ( 0 );
	}

	return ( ( peerIO == IO_KEYBOARD_ONLY ) || ( peerIO == IO_KEYBOARD_DISPLAY ) );
}

// --

int32_t
BT2_PairLE ( struct BTSMPPeer * peer, struct BTLEKeys * keys )
{
	uint8_t	 request[7];
	uint8_t	 response[7];
	uint8_t	 preq[7];
	uint8_t	 pres[7];
	uint8_t	 tk[16];
	uint8_t	 mrand[16];			// MSB first
	uint8_t	 srand[16];
	uint8_t	 confirm[16];
	uint8_t	 expected[16];
	uint8_t	 stk[16];
	uint8_t	 wire[17];
	uint8_t	 pdu[BT_SMP_PDU_MAX];
	uint8_t	 noRand[8] = { 0 };
	uint32_t length;
	uint32_t passkey;
	uint32_t byte;
	uint8_t	 got;
	int32_t	 result;

	for ( byte = 0; byte < sizeof ( *keys ); byte++ )
	{
		( (uint8_t *)keys )[byte] = 0;
	}

	request[0] = SMP_PAIRING_REQUEST;
	request[1] = IO_DISPLAY_ONLY;
	request[2] = 0;					// no out-of-band data
	request[3] = AUTH_BONDING | AUTH_MITM;
	request[4] = 16;
	request[5] = 0;					// we hand out no keys
	request[6] = KEY_ENC | KEY_ID;	// the peripheral's LTK and identity

	result = peer->Send ( peer->Context, request, 7 );

	if ( ! result )
	{
		result = Expect ( peer, SMP_PAIRING_RESPONSE, pdu, &length );
	}

	if ( result )
	{
		return ( result );
	}

	if ( length < 7 )
	{
		return ( Fail ( peer, FAIL_UNSPECIFIED ) );
	}

	Copy ( response, pdu, 7 );

	if ( ( response[4] < 7 ) || ( response[4] > 16 ) )
	{
		return ( Fail ( peer, 0x06 ) );	// encryption key size
	}

	keys->KeySize = response[4];

	// c1 takes the commands most significant byte first, which is the
	// reverse of their order on the air (Vol 3 Part H, 2.2.3).
	BT2_Reverse ( preq, request, 7 );
	BT2_Reverse ( pres, response, 7 );

	for ( byte = 0; byte < 16; byte++ )
	{
		tk[byte] = 0;
	}

	keys->Authenticated = (uint8_t)UsesPasskey ( request[3], response[1], response[3] );

	if ( keys->Authenticated )
	{
		result = peer->Random ( peer->Context, wire );

		if ( result )
		{
			return ( result );
		}

		passkey = ( ( (uint32_t)wire[0] << 24 ) | ( (uint32_t)wire[1] << 16 ) | ( (uint32_t)wire[2] << 8 ) | wire[3] ) % 1000000;
		tk[13]	= (uint8_t)( passkey >> 16 );
		tk[14]	= (uint8_t)( passkey >> 8 );
		tk[15]	= (uint8_t)passkey;

		if ( peer->Passkey )
		{
			peer->Passkey ( peer->Context, passkey );
		}
	}

	result = Random16 ( peer, mrand );

	if ( result )
	{
		return ( result );
	}

	BT2_SMPc1 ( tk, mrand, preq, pres, peer->LocalType, peer->LocalAddress, peer->PeerType, peer->PeerAddress, confirm );

	wire[0] = SMP_PAIRING_CONFIRM;
	BT2_Reverse ( &wire[1], confirm, 16 );
	result = peer->Send ( peer->Context, wire, 17 );

	if ( ! result )
	{
		result = Expect ( peer, SMP_PAIRING_CONFIRM, pdu, &length );
	}

	if ( result )
	{
		return ( result );
	}

	if ( length < 17 )
	{
		return ( Fail ( peer, FAIL_UNSPECIFIED ) );
	}

	BT2_Reverse ( confirm, &pdu[1], 16 );	// the responder's

	wire[0] = SMP_PAIRING_RANDOM;
	BT2_Reverse ( &wire[1], mrand, 16 );
	result = peer->Send ( peer->Context, wire, 17 );

	if ( ! result )
	{
		result = Expect ( peer, SMP_PAIRING_RANDOM, pdu, &length );
	}

	if ( result )
	{
		return ( result );
	}

	if ( length < 17 )
	{
		return ( Fail ( peer, FAIL_UNSPECIFIED ) );
	}

	BT2_Reverse ( srand, &pdu[1], 16 );
	BT2_SMPc1 ( tk, srand, preq, pres, peer->LocalType, peer->LocalAddress, peer->PeerType, peer->PeerAddress, expected );

	if ( ! Same ( expected, confirm, 16 ) )
	{
		return ( Fail ( peer, FAIL_CONFIRM ) );
	}

	// STK = s1(TK, Srand, Mrand), cut to the agreed key size (2.3.4)
	BT2_SMPs1 ( tk, srand, mrand, stk );

	for ( byte = 0; byte < 16U - keys->KeySize; byte++ )
	{
		stk[byte] = 0;
	}

	BT2_Reverse ( wire, stk, 16 );	// the controller takes it LSB first
	result = peer->StartEncryption ( peer->Context, wire, 0, noRand );

	if ( result )
	{
		return ( result );
	}

	// The keys the responder distributes (3.6.1), in the order it sends
	// them: LTK, then EDIV and Rand; identity key, then identity address.
	got = 0;

	while ( ( response[6] & ( KEY_ENC | KEY_ID ) ) & ~got )
	{
		result = peer->Receive ( peer->Context, pdu, &length );

		if ( result )
		{
			return ( result );
		}

		if ( ( length >= 2 ) && ( pdu[0] == SMP_PAIRING_FAILED ) )
		{
			peer->Reason = pdu[1];

			return ( BT_SMP_FAILED );
		}

		if ( ( pdu[0] == SMP_ENCRYPTION_INFO ) && ( length >= 17 ) )
		{
			Copy ( keys->LTK, &pdu[1], 16 );
		}
		else if ( ( pdu[0] == SMP_CENTRAL_ID ) && ( length >= 11 ) )
		{
			keys->EDIV = (uint16_t)( pdu[1] | ( pdu[2] << 8 ) );
			Copy ( keys->Rand, &pdu[3], 8 );
			keys->HaveLTK = 1;
			got |= KEY_ENC;
		}
		else if ( ( pdu[0] == SMP_IDENTITY_INFO ) && ( length >= 17 ) )
		{
			Copy ( keys->IRK, &pdu[1], 16 );
		}
		else if ( ( pdu[0] == SMP_IDENTITY_ADDRESS ) && ( length >= 8 ) )
		{
			keys->IdentityType = pdu[1];
			BT2_Reverse ( keys->Identity, &pdu[2], 6 );
			keys->HaveIdentity = 1;
			got |= KEY_ID;
		}
	}

	return ( keys->HaveLTK ? BT_HCI_OK : BT_SMP_NO_KEY );
}

// --

int32_t
BT2_EncryptLE ( struct BTSMPPeer * peer, const struct BTLEKeys * keys )
{
	return ( peer->StartEncryption ( peer->Context, keys->LTK, keys->EDIV, keys->Rand ) );
}

// --
