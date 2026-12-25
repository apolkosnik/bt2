/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

// --
// A Low Energy link to a peripheral: bt2 initiates with LE Create
// Connection, then runs L2CAP's fixed channels on it (ATT, LE signalling,
// SMP). Written from the Core Specification, Vol 4 Part E (HCI) 7.8.12,
// 7.7.65.1 and Vol 3 Part A (L2CAP) 4.

#include "bt2_le.h"
#include "bt2_l2cap.h"

// --

#define HCI_SET_EVENT_MASK		   0x0c01
#define HCI_READ_BUFFER_SIZE	   0x1005
#define HCI_LE_SET_EVENT_MASK	   0x2001
#define HCI_LE_READ_BUFFER_SIZE	   0x2002
#define HCI_LE_CREATE_CONNECTION   0x200d
#define HCI_LE_CREATE_CANCEL	   0x200e
#define HCI_EVENT_LE_META		   0x3e
#define LE_CONNECTION_COMPLETE	   0x01

// --

static void
Clear ( void * memory, uint32_t size )
{
	volatile uint8_t * data = memory;

	while ( size-- )
	{
		*data++ = 0;
	}
}

// --

// The controller's events: the usual ones, plus LE meta events (bit 61).
// LE events: connection complete, advertising report, connection update
// complete, remote features, long term key request.
static enum BTHCIResult
SetEventMasks ( const struct BTHCITransport * transport, struct BTHCIError * error )
{
	static const uint8_t mask[]	  = { HCI_SET_EVENT_MASK & 0xff, HCI_SET_EVENT_MASK >> 8, 8,
									  0xff, 0xff, 0xff, 0xff, 0xff, 0x1f, 0x00, 0x20 };
	static const uint8_t leMask[] = { HCI_LE_SET_EVENT_MASK & 0xff, HCI_LE_SET_EVENT_MASK >> 8, 8,
									  0x1f, 0, 0, 0, 0, 0, 0, 0 };
	uint8_t				 reply[1];
	enum BTHCIResult	 result;

	result = BT2_CompleteCommand ( transport, mask, sizeof ( mask ), reply, sizeof ( reply ), error );

	if ( result == BT_HCI_OK )
	{
		result = BT2_CompleteCommand ( transport, leMask, sizeof ( leMask ), reply, sizeof ( reply ), error );
	}

	return ( result );
}

// --

// LE data packets: their own buffers, or the shared ACL ones when the
// controller reports none (Vol 4 Part E, 7.8.2).
static enum BTHCIResult
ReadBuffers ( struct BTL2CAPLink * link, struct BTHCIError * error )
{
	static const uint8_t le[]	  = { HCI_LE_READ_BUFFER_SIZE & 0xff, HCI_LE_READ_BUFFER_SIZE >> 8, 0 };
	static const uint8_t classic[] = { HCI_READ_BUFFER_SIZE & 0xff, HCI_READ_BUFFER_SIZE >> 8, 0 };
	uint8_t				 reply[8];
	enum BTHCIResult	 result;

	result = BT2_CompleteCommand ( &link->Transport->HCI, le, sizeof ( le ), reply, 4, error );

	if ( result != BT_HCI_OK )
	{
		return ( result );
	}

	link->PacketSize  = BT_ReadLE16 ( &reply[1] );
	link->CreditLimit = reply[3];

	if ( ( ! link->PacketSize ) || ( ! link->CreditLimit ) )
	{
		result = BT2_CompleteCommand ( &link->Transport->HCI, classic, sizeof ( classic ), reply, 8, error );

		if ( result != BT_HCI_OK )
		{
			return ( result );
		}

		link->PacketSize  = BT_ReadLE16 ( &reply[1] );
		link->CreditLimit = BT_ReadLE16 ( &reply[4] );
	}

	if ( ( link->PacketSize < BT_L2CAP_HEADER + 4 ) || ( ! link->CreditLimit ) )
	{
		return ( BT_HCI_UNSUPPORTED );
	}

	link->Credits = link->CreditLimit;

	return ( BT_HCI_OK );
}

// --

// Wait for LE Connection Complete, for up to about timeouts read periods.
static enum BTHCIResult
WaitConnection ( struct BTL2CAPLink * link, uint32_t timeouts, struct BTHCIError * error )
{
	enum BTHCIResult result;

	uint8_t	 event[HCI_EVENT_MAX];
	uint32_t length;
	uint32_t reads;

	reads = 4096;

	while ( reads )
	{
		if ( BT2_LinkCancelled ( link ) )
		{
			return ( BT_RFCOMM_CANCELLED );
		}

		result = BT2_ReadEvent ( &link->Transport->HCI, event, &length, &reads, error );

		if ( result != BT_HCI_OK )
		{
			if ( ( result == BT_HCI_READ_ERROR ) && ( error->TransportError == BT_HCI_TRANSPORT_TIMEOUT ) && ( ! length )
				 && ( timeouts-- ) )
			{
				continue;
			}

			return ( result );
		}

		if ( ( event[0] == HCI_EVENT_COMMAND_STATUS ) && ( length == 6 ) && ( event[2] )
			 && ( BT_ReadLE16 ( &event[4] ) == HCI_LE_CREATE_CONNECTION ) )
		{
			error->Opcode = HCI_LE_CREATE_CONNECTION;
			error->Status = event[2];

			return ( BT_HCI_COMMAND_ERROR );
		}

		// LE meta: subevent, status, handle, role, peer type, peer, ...
		if ( ( event[0] == HCI_EVENT_LE_META ) && ( length >= 21 ) && ( event[2] == LE_CONNECTION_COMPLETE ) )
		{
			error->Opcode = HCI_LE_CREATE_CONNECTION;
			error->Status = event[3];

			if ( event[3] )
			{
				return ( BT_HCI_COMMAND_ERROR );
			}

			link->Handle = BT_ReadLE16 ( &event[4] ) & 0x0fff;

			return ( BT_HCI_OK );
		}
	}

	return ( BT_HCI_INVALID_REPLY );
}

// --

enum BTHCIResult
BT2_OpenLELink ( struct BTL2CAPLink * link, const struct BTACLTransport * transport, const uint8_t * address,
				 uint8_t addressType, uint32_t timeouts, const uint16_t * params, struct BTHCIError * error )
{
	static const uint16_t defaults[4] = { 0x18, 0x28, 0, 0x1f4 };
	uint16_t			  use[4];
	struct BTHCIError cleanupError;
	enum BTHCIResult  result;

	uint8_t	 command[3 + 25];
	uint32_t byte;

	if ( ( ! address ) || ( ! transport ) || ( ! transport->ReadACLChunk ) || ( ! transport->WriteACL ) )
	{
		return ( BT_HCI_INVALID_ARGUMENT );
	}

	{
		const uint32_t * cancel = link->Cancel;		// the caller's

		Clear ( link, sizeof ( *link ) );
		link->Cancel = cancel;
	}

	link->Transport = transport;
	link->Handle	= BT_CLASSIC_INVALID_HANDLE;
	link->PeerMTU	= BT_ATT_DEFAULT_MTU;
	link->LowEnergy = 1;

	for ( byte = 0; byte < sizeof ( link->Peer.Address ); byte++ )
	{
		link->Peer.Address[byte] = address[byte];
	}

	result = SetEventMasks ( &transport->HCI, error );

	if ( result == BT_HCI_OK )
	{
		result = ReadBuffers ( link, error );
	}

	if ( result != BT_HCI_OK )
	{
		return ( result );
	}

	for ( byte = 0; byte < 4; byte++ )
	{
		use[byte] = ( params && params[byte] ) ? params[byte] : defaults[byte];
	}

	if ( use[1] < use[0] )
	{
		use[1] = use[0];
	}

	// Scan 60 ms in every 100 ms (0.625 ms units); by default a connection
	// interval of 30 to 50 ms (1.25 ms units), no latency, 5 s supervision
	// timeout.
	command[0]	= HCI_LE_CREATE_CONNECTION & 0xff;
	command[1]	= HCI_LE_CREATE_CONNECTION >> 8;
	command[2]	= 25;
	command[3]	= 0xa0;
	command[4]	= 0x00;
	command[5]	= 0x60;
	command[6]	= 0x00;
	command[7]	= 0;			// initiator filter: this peer only
	command[8]	= addressType;

	for ( byte = 0; byte < 6; byte++ )
	{
		command[9 + byte] = address[5 - byte];
	}

	command[15] = 0;			// our public address
	command[16] = use[0] & 0xff;
	command[17] = use[0] >> 8;
	command[18] = use[1] & 0xff;
	command[19] = use[1] >> 8;
	command[20] = use[2] & 0xff;
	command[21] = use[2] >> 8;
	command[22] = use[3] & 0xff;
	command[23] = use[3] >> 8;
	command[24] = 0;
	command[25] = 0;
	command[26] = 0;
	command[27] = 0;

	error->Opcode		  = HCI_LE_CREATE_CONNECTION;
	error->Status		  = 0;
	error->TransportError = transport->HCI.StartCommand ( transport->HCI.Context, command, sizeof ( command ) );

	if ( error->TransportError )
	{
		return ( BT_HCI_WRITE_ERROR );
	}

	result = WaitConnection ( link, timeouts, error );

	if ( ( result != BT_HCI_OK ) && ( link->Handle == BT_CLASSIC_INVALID_HANDLE ) )
	{
		// Still trying to connect (the peripheral isn't advertising): stop.
		// The reset that follows any failure stops it too.
		static const uint8_t cancel[] = { HCI_LE_CREATE_CANCEL & 0xff, HCI_LE_CREATE_CANCEL >> 8, 0 };
		uint8_t				 reply[1];

		BT2_CompleteCommand ( &transport->HCI, cancel, sizeof ( cancel ), reply, sizeof ( reply ), &cleanupError );
		BT_ResetController ( &transport->HCI, &cleanupError );
	}

	return ( result );
}

// --

enum BTHCIResult
BT2_CloseLELink ( struct BTL2CAPLink * link, enum BTHCIResult previous, struct BTHCIError * error )
{
	return ( BT2_CloseDataLink ( link, previous, error ) );
}

// --
