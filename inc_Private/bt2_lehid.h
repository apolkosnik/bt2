/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

#ifndef BT2_LEHID_H
#define BT2_LEHID_H

// --
// A HID-over-GATT session with a Low Energy keyboard or mouse
// (HOGPSession.c): connect, encrypt (with saved keys, else pair), discover
// the HID service, subscribe, then pass each input report to the
// BTHIDInput until cancelled or disconnected.

#include "bt2_l2cap.h"
#include "bt2_gatt.h"
#include "bt2_smp.h"

// --

struct BTLEHIDTarget
{
	uint8_t			Address[6];		// most significant byte first
	uint8_t			AddressType;	// 0 public, 1 random
	uint8_t			HaveKeys;		// Keys holds a saved bond
	struct BTLEKeys Keys;			// in: the saved bond; out: a new one
	void *			Context;
	// Optional: keep a new bond. Called right after pairing.
	void ( *SaveKeys )( void *context, const struct BTLEKeys *keys );
	// Optional: show the passkey to type on a keyboard being paired.
	void ( *Passkey )( void *context, uint32_t passkey );
	const uint32_t *Cancel;
	uint32_t		ConnectTimeouts;	// read periods to wait for the device to advertise
	const char *	Phase;				// where it stopped, for logs
	uint32_t		Reports;			// input reports passed on
	uint8_t			SMPReason;			// why pairing failed
	uint16_t		ConnParams[5];		// see BT2_OpenLELink, then the largest ACL
										// fragment to send; 0s for the defaults
};

// The session's working state (a few KB): the caller provides it, one per
// running session.
struct BTLEHIDSession
{
	struct BTL2CAPLink	 Link;
	struct BTL2CAPPacket Packet;
	struct BTATTBearer	 ATT;
	struct BTSMPPeer	 SMP;
	struct BTHCIError *	 Error;
	struct BTLEHIDTarget *Target;
	struct BTHIDInput *	 Input;
	struct BTHOGPDevice	 Device;
	int32_t				 InputFailed;
	int32_t				 NoLinkCheck;	// LE Read Channel Map unsupported
};

enum BTHCIResult BT2_LEHIDSession( const struct BTACLTransport *transport, struct BTLEHIDTarget *target,
	struct BTHIDInput *input, struct BTLEHIDSession *work, struct BTHCIError *error );

#endif
