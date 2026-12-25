/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

#ifndef BT2_SMP_H
#define BT2_SMP_H

// --
// LE pairing as initiator (SMP.c), over a peer that carries SMP PDUs and
// starts encryption through the controller.

#include <stdint.h>

#include "Bluetooth.h"
#include "bt2_le.h"

// --

#define BT_SMP_PDU_MAX 65
#define BT_SMP_FAILED  0x1100	// the peer sent Pairing Failed, or we did: Reason
#define BT_SMP_NO_KEY  0x1101	// paired, but the peer handed over no LTK

// What bt2 keeps of a bonded LE device. LTK and Rand are as on the air
// (least significant byte first); Identity most significant byte first.
struct BTLEKeys
{
	uint8_t	 LTK[16];
	uint8_t	 Rand[8];
	uint16_t EDIV;
	uint8_t	 KeySize;
	uint8_t	 Authenticated;	// passkey, not Just Works
	uint8_t	 HaveLTK;
	uint8_t	 HaveIdentity;
	uint8_t	 IdentityType;
	uint8_t	 Identity[6];
	uint8_t	 IRK[16];
};

struct BTSMPPeer
{
	void *Context;
	int32_t ( *Send )( void *context, const uint8_t *pdu, uint32_t length );
	// The next SMP PDU; a timeout is a bt2 result (SMP allows 30 s).
	int32_t ( *Receive )( void *context, uint8_t *pdu, uint32_t *length );
	// Eight random bytes (HCI LE Rand).
	int32_t ( *Random )( void *context, uint8_t out[8] );
	// HCI LE Enable Encryption with this key, until Encryption Change.
	int32_t ( *StartEncryption )( void *context, const uint8_t ltk[16], uint16_t ediv, const uint8_t rand[8] );
	// Optional: show the six-digit passkey the user types on the device.
	void ( *Passkey )( void *context, uint32_t passkey );
	uint8_t LocalType;		// 0 public, 1 random
	uint8_t LocalAddress[6];	// most significant byte first
	uint8_t PeerType;
	uint8_t PeerAddress[6];
	uint8_t Reason;			// of a pairing failure
};

int32_t BT2_PairLE( struct BTSMPPeer *peer, struct BTLEKeys *keys );
int32_t BT2_EncryptLE( struct BTSMPPeer *peer, const struct BTLEKeys *keys );

#endif
