/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

// --
// A HID-over-GATT session over a Low Energy link. See bt2_lehid.h.
// The ATT and SMP layers (GATT.c, SMP.c) see whole PDUs; here they are
// carried on L2CAP's fixed channels, and the peripheral's LE signalling
// requests (connection parameter updates) are answered on the way.

#include <stddef.h>

#include "bt2_lehid.h"

// --

#define HCI_READ_BD_ADDR		  0x1009
#define HCI_LE_CONNECTION_UPDATE  0x2013
#define HCI_LE_READ_CHANNEL_MAP	  0x2015
#define HCI_LE_RAND				  0x2018
#define HCI_LE_ENABLE_ENCRYPTION  0x2019
#define HCI_EVENT_DISCONNECTION	  0x05
#define HCI_EVENT_ENCRYPTION	  0x08
#define HCI_EVENT_KEY_REFRESH	  0x30

#define SIGNAL_REJECT			  0x01
#define SIGNAL_PARAMETER_REQUEST  0x12
#define SIGNAL_PARAMETER_RESPONSE 0x13

#define SMP_SECURITY_REQUEST	  0x0b

#define ENCRYPTION_TIMEOUTS		  20

// --


// --

static enum BTHCIResult
WriteFixed ( struct BTLEHIDSession * session, uint16_t cid, const uint8_t * pdu, uint32_t length )
{
	return ( BT2_WriteL2CAP ( &session->Link, cid, pdu, length, session->Error ) );
}

// --

// LE signalling from the peripheral (Vol 3 Part A, 4): accept its
// connection parameters and ask the controller for them; reject the rest.
static void
ServeSignal ( struct BTLEHIDSession * session, const uint8_t * data, uint32_t length )
{
	uint8_t	 reply[8];
	uint8_t	 command[3 + 14];
	uint16_t size;

	if ( length < 4 )
	{
		return;
	}

	size = BT_ReadLE16 ( &data[2] );

	if ( ( data[0] == SIGNAL_PARAMETER_REQUEST ) && ( size == 8 ) && ( length >= 12 ) )
	{
		reply[0] = SIGNAL_PARAMETER_RESPONSE;
		reply[1] = data[1];
		reply[2] = 2;
		reply[3] = 0;
		reply[4] = 0;		// accepted
		reply[5] = 0;
		WriteFixed ( session, BT_LE_SIGNAL_CID, reply, 6 );

		command[0] = HCI_LE_CONNECTION_UPDATE & 0xff;
		command[1] = HCI_LE_CONNECTION_UPDATE >> 8;
		command[2] = 14;
		command[3] = session->Link.Handle & 0xff;
		command[4] = session->Link.Handle >> 8;

		for ( size = 0; size < 8; size++ )
		{
			command[5 + size] = data[4 + size];	// interval min/max, latency, timeout
		}

		command[13] = 0;
		command[14] = 0;
		command[15] = 0;
		command[16] = 0;

		// Its Command Status and Update Complete events are read and
		// passed over like any other.
		session->Link.Transport->HCI.StartCommand ( session->Link.Transport->HCI.Context, command, sizeof ( command ) );
	}
	else if ( ( data[0] != SIGNAL_REJECT ) && ( ! ( data[0] & 1 ) ) && ( data[1] ) )
	{
		reply[0] = SIGNAL_REJECT;
		reply[1] = data[1];
		reply[2] = 2;
		reply[3] = 0;
		reply[4] = 0;		// command not understood
		reply[5] = 0;
		WriteFixed ( session, BT_LE_SIGNAL_CID, reply, 6 );
	}
}

// --

static enum BTHCIResult CheckLink ( struct BTLEHIDSession * session );

// The next PDU on one fixed channel; signalling is served, and ATT
// requests that arrive while SMP runs are answered. A read that times
// out checks the link, so a dropped link or a controller that stopped
// answering ends the wait at once instead of after every retry.
static int32_t
ReadFixed ( struct BTLEHIDSession * session, uint16_t cid, uint8_t * pdu, uint32_t * length, uint32_t capacity )
{
	const uint8_t * value;
	uint32_t		valueLength;
	uint32_t		reads;
	uint32_t		byte;
	uint16_t		handle;
	enum BTHCIResult result;

	for ( ;; )
	{
		reads  = 64;
		result = BT2_ReadL2CAPWithTimeouts ( &session->Link, &session->Packet, &reads, 1, session->Error );

		if ( ( result == BT_ACL_READ_ERROR ) && ( session->Error->TransportError == BT_HCI_TRANSPORT_TIMEOUT )
			 && ( ! session->NoLinkCheck ) )
		{
			enum BTHCIResult check = CheckLink ( session );

			if ( check == BT_HCI_UNSUPPORTED )
			{
				session->NoLinkCheck = 1;
			}
			else if ( check != BT_HCI_OK )
			{
				return ( check );
			}

			// still connected: report the timeout as before
			session->Error->TransportError = BT_HCI_TRANSPORT_TIMEOUT;
		}

		if ( result != BT_HCI_OK )
		{
			return ( result );
		}

		if ( session->Packet.CID == BT_LE_SIGNAL_CID )
		{
			ServeSignal ( session, session->Packet.Data + BT_L2CAP_HEADER, session->Packet.Length );

			continue;
		}

		if ( session->Packet.CID == cid )
		{
			*length = session->Packet.Length < capacity ? session->Packet.Length : capacity;

			for ( byte = 0; byte < *length; byte++ )
			{
				pdu[byte] = session->Packet.Data[BT_L2CAP_HEADER + byte];
			}

			return ( BT_HCI_OK );
		}

		if ( session->Packet.CID == BT_LE_ATT_CID )
		{
			// a request or notification while pairing runs
			BT2_ATTServePeer ( &session->ATT, session->Packet.Data + BT_L2CAP_HEADER, session->Packet.Length, &handle,
							   &value, &valueLength );
		}

		// anything else, such as an SMP Security Request we already act on
	}
}

// --

static int32_t
ATTSend ( void * context, const uint8_t * pdu, uint32_t length )
{
	return ( WriteFixed ( context, BT_LE_ATT_CID, pdu, length ) );
}

// --

static int32_t
ATTReceive ( void * context, uint8_t * pdu, uint32_t * length )
{
	return ( ReadFixed ( context, BT_LE_ATT_CID, pdu, length, BT_ATT_PDU_MAX ) );
}

// --

static int32_t
SMPSend ( void * context, const uint8_t * pdu, uint32_t length )
{
	return ( WriteFixed ( context, BT_LE_SMP_CID, pdu, length ) );
}

// --

static int32_t
SMPReceive ( void * context, uint8_t * pdu, uint32_t * length )
{
	struct BTLEHIDSession * session = context;
	uint32_t		 tries;
	int32_t			 result;

	// SMP allows 30 s per step: a passkey is typed in that time.
	for ( tries = 0; tries < 20; tries++ )
	{
		result = ReadFixed ( session, BT_LE_SMP_CID, pdu, length, BT_SMP_PDU_MAX );

		if ( ( result != BT_ACL_READ_ERROR ) || ( session->Error->TransportError != BT_HCI_TRANSPORT_TIMEOUT )
			 || BT2_LinkCancelled ( &session->Link ) )
		{
			return ( result );
		}
	}

	return ( result );
}

// --

static int32_t
Random ( void * context, uint8_t out[8] )
{
	static const uint8_t command[] = { HCI_LE_RAND & 0xff, HCI_LE_RAND >> 8, 0 };
	struct BTLEHIDSession *	 session   = context;
	uint8_t				 reply[9];
	uint32_t			 byte;
	enum BTHCIResult	 result;

	result = BT2_CompleteCommand ( &session->Link.Transport->HCI, command, sizeof ( command ), reply, sizeof ( reply ),
								   session->Error );

	for ( byte = 0; ( result == BT_HCI_OK ) && ( byte < 8 ); byte++ )
	{
		out[byte] = reply[1 + byte];
	}

	return ( result );
}

// --

// HCI LE Enable Encryption, then wait for Encryption Change (or Key
// Refresh, on a link already encrypted).
static int32_t
StartEncryption ( void * context, const uint8_t ltk[16], uint16_t ediv, const uint8_t rand[8] )
{
	struct BTLEHIDSession * session = context;
	uint8_t			 command[3 + 28];
	uint8_t			 event[HCI_EVENT_MAX];
	uint32_t		 length;
	uint32_t		 reads;
	uint32_t		 timeouts;
	uint32_t		 byte;
	enum BTHCIResult result;

	command[0] = HCI_LE_ENABLE_ENCRYPTION & 0xff;
	command[1] = HCI_LE_ENABLE_ENCRYPTION >> 8;
	command[2] = 28;
	command[3] = session->Link.Handle & 0xff;
	command[4] = session->Link.Handle >> 8;

	for ( byte = 0; byte < 8; byte++ )
	{
		command[5 + byte] = rand[byte];
	}

	command[13] = ediv & 0xff;
	command[14] = ediv >> 8;

	for ( byte = 0; byte < 16; byte++ )
	{
		command[15 + byte] = ltk[byte];
	}

	session->Error->Opcode		   = HCI_LE_ENABLE_ENCRYPTION;
	session->Error->Status		   = 0;
	session->Error->TransportError = session->Link.Transport->HCI.StartCommand ( session->Link.Transport->HCI.Context,
																				 command, sizeof ( command ) );

	if ( session->Error->TransportError )
	{
		return ( BT_HCI_WRITE_ERROR );
	}

	reads	 = 4096;
	timeouts = ENCRYPTION_TIMEOUTS;

	while ( reads )
	{
		result = BT2_ReadEvent ( &session->Link.Transport->HCI, event, &length, &reads, session->Error );

		if ( result != BT_HCI_OK )
		{
			if ( ( result == BT_HCI_READ_ERROR ) && ( session->Error->TransportError == BT_HCI_TRANSPORT_TIMEOUT )
				 && ( ! length ) && ( timeouts-- ) )
			{
				continue;
			}

			return ( result );
		}

		BT2_AccountCompletedPackets ( &session->Link, event, length );

		if ( ( event[0] == HCI_EVENT_COMMAND_STATUS ) && ( length == 6 ) && ( event[2] )
			 && ( BT_ReadLE16 ( &event[4] ) == HCI_LE_ENABLE_ENCRYPTION ) )
		{
			session->Error->Status = event[2];

			return ( BT_HCI_COMMAND_ERROR );
		}

		if ( ( event[0] == HCI_EVENT_DISCONNECTION ) && ( length == 6 ) && ( BT_ReadLE16 ( &event[3] ) == session->Link.Handle ) )
		{
			session->Error->Status = event[5];

			return ( BT_HID_DISCONNECTED );
		}

		// Encryption Change: status, handle, enabled; Key Refresh: status, handle
		if ( ( ( event[0] == HCI_EVENT_ENCRYPTION ) && ( length >= 6 ) )
			 || ( ( event[0] == HCI_EVENT_KEY_REFRESH ) && ( length >= 5 ) ) )
		{
			if ( ( BT_ReadLE16 ( &event[3] ) & 0x0fff ) != session->Link.Handle )
			{
				continue;
			}

			session->Error->Status = event[2];

			if ( event[2] || ( ( event[0] == HCI_EVENT_ENCRYPTION ) && ( ! event[5] ) ) )
			{
				return ( BT_HCI_COMMAND_ERROR );	// e.g. 0x06, key missing: pair again
			}

			return ( BT_HCI_OK );
		}
	}

	return ( BT_HCI_INVALID_REPLY );
}

// --

static void
Passkey ( void * context, uint32_t passkey )
{
	struct BTLEHIDSession * session = context;

	if ( session->Target->Passkey )
	{
		session->Target->Passkey ( session->Target->Context, passkey );
	}
}

// --

static enum BTHCIResult
LocalAddress ( struct BTLEHIDSession * session )
{
	static const uint8_t command[] = { HCI_READ_BD_ADDR & 0xff, HCI_READ_BD_ADDR >> 8, 0 };
	uint8_t				 reply[7];
	enum BTHCIResult	 result;

	result = BT2_CompleteCommand ( &session->Link.Transport->HCI, command, sizeof ( command ), reply, sizeof ( reply ),
								   session->Error );

	if ( result == BT_HCI_OK )
	{
		BT2_Reverse ( session->SMP.LocalAddress, &reply[1], 6 );
		session->SMP.LocalType = 0;
	}

	return ( result );
}

// --

static void
Notification ( void * context, uint16_t handle, const uint8_t * value, uint32_t length )
{
	struct BTLEHIDSession *   session = context;
	struct BTHIDReport reports[3];
	uint32_t		   count;
	uint32_t		   index;

	if ( ( ! session->Input ) || ( session->InputFailed ) )
	{
		return;
	}

	count = BT2_HOGPTranslate ( &session->Device, handle, value, length, reports );

	for ( index = 0; index < count; index++ )
	{
		if ( ! session->Input->Report ( session->Input->Context, &reports[index] ) )
		{
			session->InputFailed = 1;

			return;
		}

		session->Target->Reports++;
	}
}

// --

// After an idle read: is the link still there? LE Read Channel Map
// (Vol 4 Part E, 7.8.20) names the handle; once the link has gone the
// controller answers Unknown Connection, or Disconnection Complete is
// waiting first.
static enum BTHCIResult
CheckLink ( struct BTLEHIDSession * session )
{
	const struct BTHCITransport *transport = &session->Link.Transport->HCI;
	struct BTHCIError *			 error	   = session->Error;
	uint8_t						 command[5];
	uint8_t						 event[HCI_EVENT_MAX];
	uint32_t					 length;
	uint32_t					 reads;
	uint32_t					 timeouts;
	enum BTHCIResult			 result;

	command[0] = HCI_LE_READ_CHANNEL_MAP & 0xff;
	command[1] = HCI_LE_READ_CHANNEL_MAP >> 8;
	command[2] = 2;
	command[3] = session->Link.Handle & 0xff;
	command[4] = session->Link.Handle >> 8;

	error->Opcode		  = HCI_LE_READ_CHANNEL_MAP;
	error->Status		  = 0;
	error->TransportError = transport->StartCommand ( transport->Context, command, sizeof ( command ) );

	if ( error->TransportError )
	{
		return ( BT_HCI_WRITE_ERROR );
	}

	reads	 = 64;
	timeouts = 0;

	while ( reads )
	{
		result = BT2_ReadEvent ( transport, event, &length, &reads, error );

		if ( result != BT_HCI_OK )
		{
			if ( ( result == BT_HCI_READ_ERROR ) && ( error->TransportError == BT_HCI_TRANSPORT_TIMEOUT ) && ( ! length )
				 && ( ++timeouts < 4 ) )
			{
				continue;
			}

			return ( result );
		}

		if ( ( event[0] == HCI_EVENT_DISCONNECTION ) && ( length == 6 ) && ( ! event[2] )
			 && ( BT_ReadLE16 ( &event[3] ) == session->Link.Handle ) )
		{
			error->Status = event[5];

			return ( BT_HID_DISCONNECTED );
		}

		BT2_AccountCompletedPackets ( &session->Link, event, length );

		if ( ( event[0] == HCI_EVENT_COMMAND_COMPLETE ) && ( length >= 6 ) && ( event[3] == command[0] )
			 && ( event[4] == command[1] ) )
		{
			error->Status = event[5];

			switch ( event[5] )
			{
				case 0:
					return ( BT_HCI_OK );
				case 1:
					return ( BT_HCI_UNSUPPORTED );
				case 2:
					return ( BT_HID_DISCONNECTED );
				default:
					return ( BT_HCI_COMMAND_ERROR );
			}
		}

		if ( ( event[0] == HCI_EVENT_COMMAND_STATUS ) && ( length == 6 ) && ( event[2] )
			 && ( BT_ReadLE16 ( &event[4] ) == HCI_LE_READ_CHANNEL_MAP ) )
		{
			error->Status = event[2];

			return ( event[2] == 2 ? BT_HID_DISCONNECTED : BT_HCI_COMMAND_ERROR );
		}
	}

	return ( BT_HCI_INVALID_REPLY );
}

// --

static enum BTHCIResult
Run ( struct BTLEHIDSession * session )
{
	struct BTLEHIDTarget *target = session->Target;
	const uint8_t *		  value;
	uint8_t				  pdu[BT_ATT_PDU_MAX];
	uint32_t			  length;
	uint32_t			  valueLength;
	uint16_t			  handle;
	int32_t				  result;

	target->Phase = "address";
	result		  = LocalAddress ( session );

	// Encrypt with the saved bond; pair when there is none, or the device
	// has lost it (Encryption Change with PIN or Key Missing).
	if ( ( result == BT_HCI_OK ) && ( target->HaveKeys ) )
	{
		target->Phase = "encrypt";
		result		  = BT2_EncryptLE ( &session->SMP, &target->Keys );

		if ( ( result == BT_HCI_COMMAND_ERROR ) && ( session->Error->Status == 0x06 ) )
		{
			target->HaveKeys = 0;
			result			 = BT_HCI_OK;
		}
		else if ( result == BT_HCI_OK )
		{
			target->HaveKeys = 2;	// encrypted
		}
	}

	if ( ( result == BT_HCI_OK ) && ( ! target->HaveKeys ) )
	{
		target->Phase = "pair";
		result		  = BT2_PairLE ( &session->SMP, &target->Keys );

		if ( result == BT_HCI_OK )
		{
			target->HaveKeys = 2;

			if ( target->SaveKeys )
			{
				target->SaveKeys ( target->Context, &target->Keys );
			}
		}
	}

	if ( result == BT_HCI_OK )
	{
		target->Phase = "discover";
		result		  = BT2_DiscoverHOGP ( &session->ATT, &session->Device );
	}

	if ( result == BT_HCI_OK )
	{
		target->Phase = "subscribe";
		result		  = BT2_SubscribeHOGP ( &session->ATT, &session->Device );
	}

	if ( result != BT_HCI_OK )
	{
		return ( result >= 0x1000 ? BT_HCI_INVALID_REPLY : (enum BTHCIResult)result );
	}

	target->Phase = "input";

	if ( ! session->Input->Start ( session->Input->Context ) )
	{
		return ( BT_HID_INPUT_ERROR );
	}

	target->Phase = NULL;

	while ( ( result == BT_HCI_OK ) && ( ! session->InputFailed ) )
	{
		if ( BT2_LinkCancelled ( &session->Link ) )
		{
			result = BT_RFCOMM_CANCELLED;

			break;
		}

		result = ATTReceive ( session, pdu, &length );

		if ( ( result == BT_ACL_READ_ERROR ) && ( session->Error->TransportError == BT_HCI_TRANSPORT_TIMEOUT ) )
		{
			result = BT_HCI_OK;		// ReadFixed checked the link

			continue;
		}

		if ( ( result == BT_HCI_OK ) && ( BT2_ATTServePeer ( &session->ATT, pdu, length, &handle, &value, &valueLength ) ) )
		{
			Notification ( session, handle, value, valueLength );
		}
	}

	session->Input->Stop ( session->Input->Context );

	if ( session->InputFailed )
	{
		result = BT_HID_INPUT_ERROR;
	}

	return ( (enum BTHCIResult)result );
}

// --

enum BTHCIResult
BT2_LEHIDSession ( const struct BTACLTransport * transport, struct BTLEHIDTarget * target, struct BTHIDInput * input,
				   struct BTLEHIDSession * work, struct BTHCIError * error )
{
	enum BTHCIResult result;
	uint32_t		 byte;

	for ( byte = 0; byte < sizeof ( *work ); byte++ )
	{
		( (volatile uint8_t *)work )[byte] = 0;
	}

	work->Error		 = error;
	work->Target		 = target;
	work->Input		 = input;
	work->Link.Cancel	 = target->Cancel;
	target->Reports		 = 0;
	target->Phase		 = "connect";

	work->ATT.Context		 = work;
	work->ATT.Send		 = ATTSend;
	work->ATT.Receive		 = ATTReceive;
	work->ATT.Notification = Notification;
	work->ATT.MTU			 = BT_ATT_DEFAULT_MTU;

	work->SMP.Context			= work;
	work->SMP.Send			= SMPSend;
	work->SMP.Receive			= SMPReceive;
	work->SMP.Random			= Random;
	work->SMP.StartEncryption = StartEncryption;
	work->SMP.Passkey			= Passkey;
	work->SMP.PeerType		= target->AddressType;

	for ( byte = 0; byte < 6; byte++ )
	{
		work->SMP.PeerAddress[byte] = target->Address[byte];
	}

	result = BT2_OpenLELink ( &work->Link, transport, target->Address, target->AddressType,
							  target->ConnectTimeouts ? target->ConnectTimeouts : 20, target->ConnParams, error );

	if ( result != BT_HCI_OK )
	{
		return ( result );
	}

	// smaller ACL fragments, for testing a controller that loses long packets
	if ( ( target->ConnParams[4] >= 5 ) && ( target->ConnParams[4] < work->Link.PacketSize ) )
	{
		work->Link.PacketSize = target->ConnParams[4];
	}

	result = Run ( work );

	target->SMPReason = work->SMP.Reason;

	return ( BT2_CloseLELink ( &work->Link, result, error ) );
}

// --
