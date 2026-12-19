/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

// --

#include <stddef.h>
#include "bt2_l2cap.h"

// --

// Headphones send their buttons as AVRCP commands on an AVCTP channel they
// open to the audio source. This is the target side of AVRCP 1.0: unit and
// subunit info, and the panel subunit's PASS THROUGH command, whose
// operations go to the link's Key callback. Everything else is answered
// NOT IMPLEMENTED.

#define AVCTP_HEADER		3
#define AVCTP_RESPONSE		0x02
#define AVCTP_INVALID_PID	0x01
#define AVCTP_PACKET_TYPE	0x0c
#define AVRCP_PID			0x110e

#define AVC_CONTROL			0x00
#define AVC_NOT_IMPLEMENTED 0x08
#define AVC_ACCEPTED		0x09
#define AVC_REJECTED		0x0a
#define AVC_STABLE			0x0c

#define AVC_PANEL			0x48 // Subunit type 9, ID 0.
#define AVC_UNIT			0xff
#define AVC_UNIT_INFO		0x30
#define AVC_SUBUNIT_INFO	0x31
#define AVC_PASS_THROUGH	0x7c

#define AVC_FRAME_MAX		64

// --

enum BTHCIResult
BT2_ServeAVCTP ( struct BTL2CAPLink * link, const uint8_t * data, uint32_t length, struct BTHCIError * error )
{
	const uint8_t * frame;
	uint8_t			reply[AVCTP_HEADER + AVC_FRAME_MAX];
	uint32_t		size;
	uint32_t		byte;
	uint8_t			operation;

	// Single, unfragmented commands only.
	if ( ( length < AVCTP_HEADER ) || ( data[0] & ( AVCTP_PACKET_TYPE | AVCTP_RESPONSE ) ) )
	{
		return ( BT_HCI_OK );
	}

	reply[0] = ( data[0] & 0xf0 ) | AVCTP_RESPONSE;
	reply[1] = data[1];
	reply[2] = data[2];

	if ( ( ( data[1] << 8 ) | data[2] ) != AVRCP_PID )
	{
		reply[0] |= AVCTP_INVALID_PID;

		return ( BT2_WriteL2CAP ( link, link->AVCTPRemoteCID, reply, AVCTP_HEADER, error ) );
	}

	frame = data + AVCTP_HEADER;
	size  = length - AVCTP_HEADER;

	if ( size < 3 )
	{
		return ( BT_HCI_OK );
	}

	if ( size > AVC_FRAME_MAX )
	{
		size = AVC_FRAME_MAX;
	}

	for ( byte = 0; byte < size; byte++ )
	{
		reply[AVCTP_HEADER + byte] = frame[byte];
	}

	reply[AVCTP_HEADER] = AVC_NOT_IMPLEMENTED;

	switch ( frame[2] )
	{
		case AVC_UNIT_INFO:
		{
			if ( ( frame[1] == AVC_UNIT ) && ( size >= 8 ) )
			{
				// One panel unit, no company ID.
				reply[AVCTP_HEADER]		= AVC_STABLE;
				reply[AVCTP_HEADER + 3] = 0x07;
				reply[AVCTP_HEADER + 4] = AVC_PANEL;
				reply[AVCTP_HEADER + 5] = 0xff;
				reply[AVCTP_HEADER + 6] = 0xff;
				reply[AVCTP_HEADER + 7] = 0xff;
				size					= 8;
			}

			break;
		}

		case AVC_SUBUNIT_INFO:
		{
			if ( ( frame[1] == AVC_UNIT ) && ( size >= 8 ) )
			{
				// Page 0 lists the one panel subunit.
				reply[AVCTP_HEADER]		= AVC_STABLE;
				reply[AVCTP_HEADER + 3] = ( frame[3] & 0x70 ) | 0x07;
				reply[AVCTP_HEADER + 4] = ( frame[3] & 0x70 ) ? 0xff : AVC_PANEL;
				reply[AVCTP_HEADER + 5] = 0xff;
				reply[AVCTP_HEADER + 6] = 0xff;
				reply[AVCTP_HEADER + 7] = 0xff;
				size					= 8;
			}

			break;
		}

		case AVC_PASS_THROUGH:
		{
			if ( ( frame[0] != AVC_CONTROL ) || ( frame[1] != AVC_PANEL ) || ( size < 5 ) )
			{
				reply[AVCTP_HEADER] = AVC_REJECTED;

				break;
			}

			operation = frame[3] & 0x7f;

			if ( ( link->Key ) && ( link->Key ( link->KeyContext, operation, ! ( frame[3] & 0x80 ) ) ) )
			{
				reply[AVCTP_HEADER] = AVC_ACCEPTED;
			}

			break;
		}

		default:
		{
			break;
		}
	}

	return ( BT2_WriteL2CAP ( link, link->AVCTPRemoteCID, reply, AVCTP_HEADER + size, error ) );
}

// --

// Answers what the peer sent while the caller only writes, such as during
// an audio stream: signals, SDP queries and AVRCP commands. Needs a transport
// that can poll for ACL data without waiting.
enum BTHCIResult
BT2_PollL2CAP ( struct BTL2CAPLink * link, struct BTHCIError * error )
{
	struct BTL2CAPPacket   pdu;
	struct BTL2CAPSignal   signal;
	enum BTHCIResult	   result;
	const uint8_t *		   chunk;
	const uint8_t *		   cursor;
	uint32_t			   chunkLength;
	uint32_t			   remaining;
	uint32_t			   reads;
	uint32_t			   round;
	int32_t				   status;

	if ( ! link->PollACLChunk )
	{
		return ( BT_HCI_OK );
	}

	for ( round = 0; round < 4; round++ )
	{
		chunk		= NULL;
		chunkLength = 0;
		status		= link->PollACLChunk ( link->Transport->HCI.Context, &chunk, &chunkLength );

		if ( ( status == BT_HCI_TRANSPORT_TIMEOUT ) || ( ( ! status ) && ( ! chunkLength ) ) )
		{
			return ( BT_HCI_OK );
		}

		if ( status )
		{
			error->TransportError = status;

			return ( BT_ACL_READ_ERROR );
		}

		link->PendingChunk	= chunk;
		link->PendingLength = chunkLength;
		link->Polling		= 1;
		pdu.CID				= 0;
		reads				= 16;

		result = BT2_ReadL2CAP ( link, &pdu, &reads, error );

		link->Polling	   = 0;
		link->PendingChunk = NULL;

		if ( result != BT_HCI_OK )
		{
			// The rest of a packet that never came: nothing to answer.
			return ( ( result == BT_ACL_READ_ERROR ) && ( error->TransportError == BT_HCI_TRANSPORT_TIMEOUT )
					 ? BT_HCI_OK : result );
		}

		if ( pdu.CID != BT_L2CAP_SIGNAL_CID )
		{
			continue; // Served by the read already, or nobody's while streaming.
		}

		cursor	  = pdu.Data + BT_L2CAP_HEADER;
		remaining = pdu.Length;

		while ( BT2_DecodeSignal ( &cursor, &remaining, &signal ) )
		{
			result = BT2_ServiceSignal ( link, &signal, error );

			if ( result != BT_HCI_OK )
			{
				return ( result );
			}
		}
	}

	return ( BT_HCI_OK );
}

// --
