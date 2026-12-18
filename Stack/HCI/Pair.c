
/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

// --

#include <stddef.h>
#include "bt2_hci.h"

// --

#define HCI_CREATE_CONNECTION			  0x0405
#define HCI_DISCONNECT					  0x0406
#define HCI_LINK_KEY_REPLY				  0x040b
#define HCI_LINK_KEY_NEGATIVE_REPLY		  0x040c
#define HCI_PIN_CODE_REPLY				  0x040d
#define HCI_PIN_CODE_NEGATIVE_REPLY		  0x040e
#define HCI_AUTHENTICATION_REQUESTED	  0x0411
#define HCI_SET_CONNECTION_ENCRYPTION	  0x0413

#define HCI_READ_LOCAL_VERSION			  0x1001

#define HCI_IO_CAPABILITY_REPLY         0x042b
#define HCI_CONFIRMATION_REPLY          0x042c
#define HCI_CONFIRMATION_NEGATIVE_REPLY 0x042d
#define HCI_PASSKEY_NEGATIVE_REPLY      0x042f
#define HCI_OOB_NEGATIVE_REPLY          0x0433
#define HCI_IO_CAPABILITY_NEGATIVE_REPLY 0x0434

#define HCI_EVENT_CONNECTION_COMPLETE	  0x03
#define HCI_EVENT_DISCONNECTION_COMPLETE  0x05
#define HCI_EVENT_AUTHENTICATION_COMPLETE 0x06
#define HCI_EVENT_ENCRYPTION_CHANGE		  0x08
#define HCI_EVENT_PIN_CODE_REQUEST		  0x16
#define HCI_EVENT_LINK_KEY_REQUEST		  0x17
#define HCI_EVENT_LINK_KEY_NOTIFICATION	  0x18
#define HCI_EVENT_IO_CAPABILITY_REQUEST  0x31
#define HCI_EVENT_IO_CAPABILITY_RESPONSE 0x32
#define HCI_EVENT_CONFIRMATION_REQUEST   0x33
#define HCI_EVENT_PASSKEY_REQUEST        0x34
#define HCI_EVENT_OOB_REQUEST            0x35
#define HCI_EVENT_SIMPLE_PAIRING_COMPLETE 0x36

#define HCI_DEBUG_COMBINATION_KEY		  3
#define HCI_JUST_WORKS_P192_KEY 4
#define HCI_JUST_WORKS_P256_KEY 7

// --

static uint16_t
ReadLE16 ( const uint8_t * bytes )
{
	return ( bytes[0] | ( (uint16_t)bytes[1] << 8 ) );
}

// --

static int
MatchesAddress ( const struct BTPairRequest * pair, const uint8_t * wire )
{
	uint32_t byte;

	for ( byte = 0; byte < sizeof ( pair->Address ); byte++ )
	{
		if ( wire[byte] != pair->Address[5 - byte] )
		{
			return ( 0 );
		}
	}

	return ( 1 );
}

// --

static enum BTHCIResult
SendPairCommand ( const struct BTHCITransport * transport, uint16_t opcode, uint8_t * command, uint8_t length,
				  struct BTHCIError * error )
{
	command[0]	  = opcode & 0xff;
	command[1]	  = opcode >> 8;
	command[2]	  = length;
	error->Opcode = opcode;
	error->Status = 0;

	error->TransportError = transport->StartCommand ( transport->Context, command, length + 3U );

	return ( error->TransportError ? BT_HCI_WRITE_ERROR : BT_HCI_OK );
}

// --

static enum BTHCIResult
EnableSimplePairing ( const struct BTHCITransport * transport, int required, struct BTHCIError * error )
{
	enum BTHCIResult result;

	// Retain the reset event mask and add the six Secure Simple Pairing events.
	static const uint8_t mask[] = { 0x01, 0x0c, 8, 0xff, 0xff, 0xff, 0xff, 0xff, 0x1f, 0x3f, 0 };
	static const uint8_t mode[] = { 0x56, 0x0c, 1, 1 };
	uint8_t reply[1];

	result = BT2_CompleteCommand ( transport, mode, sizeof ( mode ), reply, sizeof ( reply ), error );

	if ( result == BT_HCI_OK )
	{
		return ( BT2_CompleteCommand ( transport, mask, sizeof ( mask ), reply, sizeof ( reply ), error ) );
	}

	if ( ( result == BT_HCI_COMMAND_ERROR ) && ( ( error->Status == 0x01 ) || ( error->Status == 0x11 ) ) )
	{
		// A saved legacy key can still be used with a pre-SSP controller.
		return ( required ? BT_HCI_UNSUPPORTED : BT_HCI_OK );
	}

	return ( result );
}

// --

static enum BTHCIResult
SimplePairingEvent ( const struct BTHCITransport * transport, const struct BTPairRequest * pair, struct BTPairKeys * keys,
	const uint8_t * event, uint32_t length, struct BTHCIError * error )
{
	enum BTHCIResult result;

	uint8_t command[12];
	uint8_t size;
	uint16_t opcode;
	uint32_t byte;
	int allowed;

	if ( event[0] == HCI_EVENT_SIMPLE_PAIRING_COMPLETE )
	{
		if ( ( length != 9 ) || ( ! MatchesAddress ( pair, &event[3] ) ) )
		{
			return ( BT_HCI_OK );
		}

		if ( event[2] )
		{
			error->Status = event[2];

			return ( BT_HCI_COMMAND_ERROR );
		}

		if ( ( keys ) && ( keys->JustWorks ) && ( keys->Confirmed ) )
		{
			keys->Complete = 1;
		}

		return ( BT_HCI_OK );
	}

	if ( ( length < 8 ) || ( ! MatchesAddress ( pair, &event[2] ) ) )
	{
		return ( BT_HCI_OK );
	}

	allowed = ( keys ) && ( keys->JustWorks );

	if ( event[0] == HCI_EVENT_IO_CAPABILITY_RESPONSE )
	{
		if ( allowed )
		{
			// A peer that needs MITM protection or OOB data needs a different association model.
			keys->PeerAllows = ( length == 11 ) && ( event[8] <= 4 ) && ( ! event[9] ) &&
				( ( event[10] == 2 ) || ( event[10] == 4 ) );
		}

		return ( BT_HCI_OK );
	}

	for ( byte = 0; byte < 6; byte++ )
	{
		command[3 + byte] = event[2 + byte];
	}

	size = 6;

	if ( ( event[0] == HCI_EVENT_IO_CAPABILITY_REQUEST ) && ( length == 8 ) )
	{
		if ( allowed )
		{
			opcode = HCI_IO_CAPABILITY_REPLY;
			command[9] = 3;  // NoInputNoOutput
			command[10] = 0; // No out-of-band data
			command[11] = 2; // Dedicated bonding, MITM protection not required
			size = 9;
		}
		else
		{
			opcode = HCI_IO_CAPABILITY_NEGATIVE_REPLY;
			command[9] = 0x18; // Pairing not allowed
			size = 7;
		}
	}
	else if ( ( event[0] == HCI_EVENT_CONFIRMATION_REQUEST ) && ( length == 12 ) )
	{
		opcode = ( ( allowed ) && ( keys->CapabilityReplied ) && ( keys->PeerAllows ) ) ?
			HCI_CONFIRMATION_REPLY : HCI_CONFIRMATION_NEGATIVE_REPLY;
	}
	else if ( ( event[0] == HCI_EVENT_PASSKEY_REQUEST ) && ( length == 8 ) )
	{
		opcode = HCI_PASSKEY_NEGATIVE_REPLY;
	}
	else if ( ( event[0] == HCI_EVENT_OOB_REQUEST ) && ( length == 8 ) )
	{
		opcode = HCI_OOB_NEGATIVE_REPLY;
	}
	else
	{
		return ( BT_HCI_OK );
	}

	result = SendPairCommand ( transport, opcode, command, size, error );

	if ( result == BT_HCI_OK )
	{
		if ( opcode == HCI_IO_CAPABILITY_REPLY )
		{
			keys->CapabilityReplied = 1;
		}
		else if ( opcode == HCI_CONFIRMATION_REPLY )
		{
			keys->Confirmed = 1;
		}
	}

	return ( result );
}

// --

static enum BTHCIResult
ReplyToPairRequest ( const struct BTHCITransport * transport, const struct BTPairRequest * pair, struct BTPairKeys * keys,
					 const uint8_t * event, struct BTHCIError * error )
{
	enum BTHCIResult result;

	uint8_t	 command[3 + 6 + 1 + BT_PIN_MAX];
	uint8_t	 length;
	uint16_t opcode;
	uint32_t byte;

	for ( byte = 0; byte < 6; byte++ )
	{
		command[3 + byte] = event[2 + byte];
	}

	length = 6;

	if ( event[0] == HCI_EVENT_PIN_CODE_REQUEST )
	{
		opcode = HCI_PIN_CODE_NEGATIVE_REPLY;

		if ( pair->PINLength )
		{
			opcode	   = HCI_PIN_CODE_REPLY;
			length	   = 7 + BT_PIN_MAX;
			command[9] = pair->PINLength;

			for ( byte = 0; byte < BT_PIN_MAX; byte++ )
			{
				command[10 + byte] = byte < pair->PINLength ? pair->PIN[byte] : 0;
			}
		}
	}
	else
	{
		opcode = HCI_LINK_KEY_NEGATIVE_REPLY;

		if ( ( keys ) && ( keys->Saved ) )
		{
			opcode = HCI_LINK_KEY_REPLY;
			length = 6 + BT_LINK_KEY_SIZE;

			for ( byte = 0; byte < BT_LINK_KEY_SIZE; byte++ )
			{
				command[9 + byte] = keys->Saved[byte];
			}
		}
	}

	result = SendPairCommand ( transport, opcode, command, length, error );

	for ( byte = 9; byte < sizeof ( command ); byte++ )
	{
		( (volatile uint8_t *)command )[byte] = 0;
	}

	if ( ( result == BT_HCI_OK ) && ( opcode == HCI_LINK_KEY_REPLY ) )
	{
		keys->Sent = 1;
	}

	return ( result );
}

// --

static enum BTHCIResult
WaitPairEvent ( const struct BTHCITransport * transport, const struct BTPairRequest * pair, struct BTPairKeys * keys,
				uint8_t expected, uint16_t * handle, struct BTHCIError * error )
{
	enum BTHCIResult result;

	uint8_t	 event[HCI_EVENT_MAX];
	uint32_t length;
	uint32_t reads;
	uint32_t timeouts;
	uint32_t timeoutLimit;
	uint32_t byte;
	uint16_t operation;
	uint16_t opcode;

	operation	 = error->Opcode;
	reads		 = 256;
	timeouts	 = 0;
	timeoutLimit = expected == HCI_EVENT_DISCONNECTION_COMPLETE ? 4 : 24;

	while ( reads )
	{
		result = BT2_ReadEvent ( transport, event, &length, &reads, error );

		if ( result != BT_HCI_OK )
		{
			if ( ( result == BT_HCI_READ_ERROR ) && ( error->TransportError == BT_HCI_TRANSPORT_TIMEOUT ) && ( ! length )
				 && ( ++timeouts < timeoutLimit ) )
			{
				continue;
			}

			return ( result );
		}

		if ( ( event[0] == HCI_EVENT_COMMAND_STATUS ) && ( length == 6 ) && ( ReadLE16 ( &event[4] ) == operation )
			 && ( event[2] ) )
		{
			error->Status = event[2];

			return ( BT_HCI_COMMAND_ERROR );
		}

		if ( ( event[0] == HCI_EVENT_COMMAND_COMPLETE ) && ( length >= 6 ) )
		{
			opcode = ReadLE16 ( &event[3] );

			if ( ( event[5] ) && ( ( ( opcode >= HCI_LINK_KEY_REPLY ) && ( opcode <= HCI_PIN_CODE_NEGATIVE_REPLY ) ) ||
				( opcode == HCI_IO_CAPABILITY_REPLY ) || ( opcode == HCI_CONFIRMATION_REPLY ) ||
				( opcode == HCI_CONFIRMATION_NEGATIVE_REPLY ) || ( opcode == HCI_PASSKEY_NEGATIVE_REPLY ) ||
				( opcode == HCI_OOB_NEGATIVE_REPLY ) || ( opcode == HCI_IO_CAPABILITY_NEGATIVE_REPLY ) ) )
			{
				error->Opcode = opcode;
				error->Status = event[5];

				return ( BT_HCI_COMMAND_ERROR );
			}
		}

		if ( ( event[0] == HCI_EVENT_LINK_KEY_NOTIFICATION ) && ( length == 25 ) )
		{
			if ( ( keys ) && ( ! keys->Saved ) && ( event[24] != HCI_DEBUG_COMBINATION_KEY )
				 && ( ( ! keys->JustWorks ) || ( ( keys->Confirmed ) && ( ( event[24] == HCI_JUST_WORKS_P192_KEY ) || ( event[24] == HCI_JUST_WORKS_P256_KEY ) ) ) )
				 && ( MatchesAddress ( pair, &event[2] ) ) )
			{
				for ( byte = 0; byte < BT_LINK_KEY_SIZE; byte++ )
				{
					keys->New[byte] = event[8 + byte];
				}

				keys->NewValid = 1;
			}

			for ( byte = 0; byte < BT_LINK_KEY_SIZE; byte++ )
			{
				( (volatile uint8_t *)event )[8 + byte] = 0;
			}

			continue;
		}

		if ( ( expected != HCI_EVENT_DISCONNECTION_COMPLETE ) &&
			( event[0] >= HCI_EVENT_IO_CAPABILITY_REQUEST ) && ( event[0] <= HCI_EVENT_SIMPLE_PAIRING_COMPLETE ) )
		{
			result = SimplePairingEvent ( transport, pair, keys, event, length, error );

			if ( result != BT_HCI_OK )
			{
				return ( result );
			}

			error->Opcode = operation;

			continue;
		}

		if ( ( expected != HCI_EVENT_DISCONNECTION_COMPLETE ) && ( length == 8 )
			 && ( ( event[0] == HCI_EVENT_PIN_CODE_REQUEST ) || ( event[0] == HCI_EVENT_LINK_KEY_REQUEST ) )
			 && ( MatchesAddress ( pair, &event[2] ) ) )
		{
			result = ReplyToPairRequest ( transport, pair, keys, event, error );

			if ( result != BT_HCI_OK )
			{
				return ( result );
			}

			error->Opcode = operation;

			continue;
		}

		if ( ( event[0] == HCI_EVENT_DISCONNECTION_COMPLETE ) && ( length == 6 ) && ( ReadLE16 ( &event[3] ) == *handle )
			 && ( expected != HCI_EVENT_DISCONNECTION_COMPLETE ) )
		{
			error->Status = event[5];

			return ( BT_HCI_COMMAND_ERROR );
		}

		if ( event[0] != expected )
		{
			continue;
		}

		if ( expected == HCI_EVENT_CONNECTION_COMPLETE )
		{
			if ( ( length != 13 ) || ( ! MatchesAddress ( pair, &event[5] ) ) )
			{
				continue;
			}

			if ( ! event[2] )
			{
				*handle = ReadLE16 ( &event[3] );

				if ( event[11] != 1 )
				{
					return ( BT_HCI_INVALID_REPLY );
				}
			}
		}
		else
		{
			if ( ( length != ( expected == HCI_EVENT_AUTHENTICATION_COMPLETE ? 5U : 6U ) )
				 || ( ReadLE16 ( &event[3] ) != *handle ) )
			{
				continue;
			}

			if ( ( expected == HCI_EVENT_ENCRYPTION_CHANGE ) && ( ! event[2] ) && ( ! event[5] ) )
			{
				return ( BT_HCI_INVALID_REPLY );
			}
		}

		error->Status = event[2];

		return ( error->Status ? BT_HCI_COMMAND_ERROR : BT_HCI_OK );
	}

	return ( BT_HCI_INVALID_REPLY );
}

// --

static uint16_t
ControllerPacketTypes ( const struct BTHCITransport * transport, uint16_t packetTypes )
{
	struct BTHCIError versionError;
	enum BTHCIResult  result;

	uint8_t version[9];

	result = BT_HCICommand ( transport, HCI_READ_LOCAL_VERSION, version, sizeof ( version ), &versionError );

	// A Bluetooth 1.2 controller refuses Create Connection with status 0x12
	// when the EDR exclusion bits, reserved there, are set.
	if ( ( result == BT_HCI_OK ) && ( version[1] < 3 ) )
	{
		packetTypes = (uint16_t)( packetTypes & ~BT_ACL_PACKETS_EDR );
	}

	return ( packetTypes );
}

// --

enum BTHCIResult
BT2_OpenClassicLink ( const struct BTHCITransport * transport, const struct BTPairRequest * pair, struct BTPairKeys * keys,
					  uint16_t packetTypes, uint16_t * handle, struct BTHCIError * error )
{
	enum BTHCIResult result;

	uint8_t	 command[16];
	uint32_t byte;

	if ( ( keys ) && ( ( keys->Saved ) || ( keys->JustWorks ) ) )
	{
		result = EnableSimplePairing ( transport, keys->JustWorks, error );

		if ( result != BT_HCI_OK )
		{
			return ( result );
		}
	}

	packetTypes = ControllerPacketTypes ( transport, packetTypes );

	for ( byte = 0; byte < sizeof ( pair->Address ); byte++ )
	{
		command[3 + byte] = pair->Address[5 - byte];
	}

	// Keep role switching and cached clock offset disabled.
	command[9]	= packetTypes & 0xff;
	command[10] = packetTypes >> 8;
	command[11] = 2;
	command[12] = 0;
	command[13] = 0;
	command[14] = 0;
	command[15] = 0;

	result = SendPairCommand ( transport, HCI_CREATE_CONNECTION, command, 13, error );

	if ( result != BT_HCI_OK )
	{
		return ( result );
	}

	return ( WaitPairEvent ( transport, pair, keys, HCI_EVENT_CONNECTION_COMPLETE, handle, error ) );
}

// --

enum BTHCIResult
BT2_AcceptClassicLink ( const struct BTHCITransport * transport, const struct BTPairRequest * pair, struct BTPairKeys * keys,
						uint16_t * handle, struct BTHCIError * error )
{
	enum BTHCIResult result;

	uint8_t	 command[10];
	uint32_t byte;

	for ( byte = 0; byte < 6; byte++ )
	{
		command[3 + byte] = pair->Address[5 - byte];
	}

	command[9] = 1; // Remain peripheral.

	result = SendPairCommand ( transport, 0x0409, command, 7, error );

	if ( result != BT_HCI_OK )
	{
		return ( result );
	}

	return ( WaitPairEvent ( transport, pair, keys, HCI_EVENT_CONNECTION_COMPLETE, handle, error ) );
}

// --

static enum BTHCIResult
LinkCommand ( const struct BTHCITransport * transport, const struct BTPairRequest * pair, struct BTPairKeys * keys,
			  uint16_t opcode, uint8_t parameter, uint8_t expected, uint16_t * handle, struct BTHCIError * error )
{
	enum BTHCIResult result;

	uint8_t command[6];

	command[3] = *handle & 0xff;
	command[4] = *handle >> 8;
	command[5] = parameter;

	result = SendPairCommand ( transport, opcode, command, opcode == HCI_AUTHENTICATION_REQUESTED ? 2 : 3, error );

	if ( result != BT_HCI_OK )
	{
		return ( result );
	}

	return ( WaitPairEvent ( transport, pair, keys, expected, handle, error ) );
}

// --

enum BTHCIResult
BT2_CloseClassicLink ( const struct BTHCITransport * transport, const struct BTPairRequest * pair, struct BTPairKeys * keys,
					   uint16_t handle, struct BTHCIError * error )
{
	struct BTHCIError resetError;
	enum BTHCIResult  result;

	if ( handle == BT_CLASSIC_INVALID_HANDLE )
	{
		// An incomplete Create Connection may still have paging in progress.
		return ( BT_ResetController ( transport, error ) );
	}

	result = LinkCommand ( transport, pair, keys, HCI_DISCONNECT, 0x13, HCI_EVENT_DISCONNECTION_COMPLETE, &handle, error );

	if ( result != BT_HCI_OK )
	{
		BT_ResetController ( transport, &resetError );
	}

	return ( result );
}

// --

enum BTHCIResult
BT2_AuthenticateClassicLink ( const struct BTHCITransport * transport, const struct BTPairRequest * pair,
							  struct BTPairKeys * keys, uint16_t handle, struct BTHCIError * error )
{
	enum BTHCIResult result;

	result = LinkCommand ( transport, pair, keys, HCI_AUTHENTICATION_REQUESTED, 0, HCI_EVENT_AUTHENTICATION_COMPLETE, &handle,
						   error );

	if ( result == BT_HCI_OK )
	{
		result = LinkCommand ( transport, pair, keys, HCI_SET_CONNECTION_ENCRYPTION, 1, HCI_EVENT_ENCRYPTION_CHANGE, &handle,
							   error );
	}

	return ( result );
}

// --

enum BTHCIResult
BT2_PairWithKeys ( const struct BTHCITransport * transport, const struct BTPairRequest * pair, struct BTPairKeys * keys,
				   struct BTHCIError * error )
{
	struct BTHCIError cleanupError;
	enum BTHCIResult  result;
	enum BTHCIResult  cleanupResult;

	uint16_t handle;

	if ( ( ! pair ) || ( pair->PINLength > BT_PIN_MAX ) || ( ( ! pair->PINLength ) && ( ( ! keys ) || ( ( ! keys->Saved ) && ( ! keys->JustWorks ) ) ) ) )
	{
		return ( BT_HCI_INVALID_ARGUMENT );
	}

	handle = BT_CLASSIC_INVALID_HANDLE;

	result = BT2_OpenClassicLink ( transport, pair, keys, BT_ACL_PACKETS_DM1, &handle, error );

	if ( result == BT_HCI_OK )
	{
		result = BT2_AuthenticateClassicLink ( transport, pair, keys, handle, error );
	}

	cleanupResult = BT2_CloseClassicLink ( transport, pair, keys, handle, &cleanupError );

	if ( ( result == BT_HCI_OK ) && ( cleanupResult != BT_HCI_OK ) )
	{
		*error = cleanupError;

		return ( cleanupResult );
	}

	if ( ( result == BT_HCI_OK ) && ( keys ) && ( keys->JustWorks ) && ( ! keys->Complete ) )
	{
		return ( BT_HCI_INVALID_REPLY );
	}

	return ( result );
}

// --

enum BTHCIResult
BT_Pair ( const struct BTHCITransport * transport, const struct BTPairRequest * pair, struct BTHCIError * error )
{
	return ( BT2_PairWithKeys ( transport, pair, NULL, error ) );
}

// --
