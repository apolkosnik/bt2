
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

#define HCI_ACL_HEADER_SIZE		4
#define HCI_ACL_PACKET_MAX		( 4096 + HCI_ACL_HEADER_SIZE )
#define HCI_ACL_HANDLE_MASK		0x0fff
#define HCI_ACL_PB_CONTINUATION 0x1000
#define HCI_ACL_PB_MASK			0x3000
#define HCI_ACL_BROADCAST_MASK	0xc000

// --

static enum BTHCIResult
ReadACLFrame ( struct BTL2CAPLink * link, uint8_t * packet, uint32_t * length, uint32_t * reads,
			   struct BTL2CAPReadWindow * window, int assembling, struct BTHCIError * error )
{
	const uint8_t * chunk;
	uint32_t		chunkLength;
	uint32_t		total;
	uint32_t		byte;
	uint32_t		deadline;

	*length = 0;
	total	= HCI_ACL_PACKET_MAX;

	while ( *reads )
	{
		if ( BT2_LinkCancelled ( link ) )
		{
			return ( BT_RFCOMM_CANCELLED );
		}

		if ( window->Now )
		{
			// A reply already on the wire gets a bounded window to finish.
			deadline = ( assembling || *length ) ? window->AssemblyDeadline : window->Deadline;

			if ( (int32_t)( window->Now ( window->Context ) - deadline ) >= 0 )
			{
				error->TransportError = BT_HCI_TRANSPORT_TIMEOUT;

				return ( BT_ACL_READ_ERROR );
			}
		}

		( *reads )--;

		if ( link->PendingChunk )
		{
			// A chunk BT2_PollL2CAP already took from the transport.
			chunk				  = link->PendingChunk;
			chunkLength			  = link->PendingLength;
			link->PendingChunk	  = NULL;
			error->TransportError = 0;
		}
		else
		{
			error->TransportError = link->Transport->ReadACLChunk ( link->Transport->HCI.Context, &chunk, &chunkLength );
		}

		if ( error->TransportError )
		{
			// A USB poll may time out between chunks of the same HCI packet.
			if ( ( error->TransportError == BT_HCI_TRANSPORT_TIMEOUT ) &&
				( ( window->Now ) || ( ++window->Timeouts < window->TimeoutLimit ) ) )
			{
				continue;
			}

			return ( BT_ACL_READ_ERROR );
		}

		if ( chunkLength > total - *length )
		{
			break;
		}

		for ( byte = 0; byte < chunkLength; byte++ )
		{
			packet[*length + byte] = chunk[byte];
		}

		*length += chunkLength;

		if ( *length >= HCI_ACL_HEADER_SIZE )
		{
			total = HCI_ACL_HEADER_SIZE + BT_ReadLE16 ( &packet[2] );

			if ( ( total > HCI_ACL_PACKET_MAX ) || ( *length > total ) )
			{
				break;
			}

			if ( *length == total )
			{
				return ( BT_HCI_OK );
			}
		}
	}

	return ( error->TransportError ? BT_ACL_READ_ERROR : BT_HCI_INVALID_REPLY );
}

// --

enum BTHCIResult
BT2_ReadL2CAPWindow ( struct BTL2CAPLink * link, struct BTL2CAPPacket * pdu, uint32_t * reads,
	struct BTL2CAPReadWindow * window, struct BTHCIError * error )
{
	enum BTHCIResult result;

	uint8_t	 packet[HCI_ACL_PACKET_MAX];
	uint32_t length;
	uint32_t used;
	uint32_t byte;
	uint16_t header;
	uint16_t pduLength;
	int		 assembling;

	link->CreditReadFailed = 0;
	window->Partial = 0;
	used		  = 0;
	assembling	  = 0;
	error->Opcode = 0;
	error->Status = 0;
	error->TransportError = 0;

	while ( *reads )
	{
		// A poll reads what had arrived, and the rest of a PDU it started, but waits for nothing new.
		if ( ( link->Polling ) && ( ! link->PendingChunk ) && ( ! assembling ) )
		{
			pdu->CID	= 0;
			pdu->Length = 0;

			return ( BT_HCI_OK );
		}

		result = ReadACLFrame ( link, packet, &length, reads, window, assembling, error );

		if ( result != BT_HCI_OK )
		{
			window->Partial = ( length || assembling );

			return ( result );
		}

		header = BT_ReadLE16 ( packet );

		if ( ( ( header & HCI_ACL_HANDLE_MASK ) != link->Handle ) || ( header & HCI_ACL_BROADCAST_MASK ) )
		{
			continue;
		}

		if ( ( header & HCI_ACL_PB_MASK ) != HCI_ACL_PB_CONTINUATION )
		{
			used	   = 0;
			assembling = 1;
		}

		length -= HCI_ACL_HEADER_SIZE;

		if ( ( ! assembling ) || ( length > sizeof ( pdu->Data ) - used ) )
		{
			assembling = 0;

			continue;
		}

		for ( byte = 0; byte < length; byte++ )
		{
			pdu->Data[used + byte] = packet[HCI_ACL_HEADER_SIZE + byte];
		}

		used += length;

		if ( used < BT_L2CAP_HEADER )
		{
			continue;
		}

		pduLength = BT_ReadLE16 ( pdu->Data );

		if ( ( pduLength > BT_L2CAP_MTU ) || ( used > BT_L2CAP_HEADER + (uint32_t)pduLength ) )
		{
			assembling = 0;

			continue;
		}

		if ( used == BT_L2CAP_HEADER + (uint32_t)pduLength )
		{
			pdu->Length = pduLength;
			pdu->CID	= BT_ReadLE16 ( &pdu->Data[2] );

			// The peer's queries on our SDP channel are answered here, whatever the caller waits for.
			if ( ( link->SDPRemoteCID ) && ( pdu->CID == BT_SDP_SERVER_CID ) )
			{
				result = BT2_ServeSDP ( link, pdu->Data + BT_L2CAP_HEADER, pduLength, error );

				if ( ( result != BT_HCI_OK ) || ( link->Polling ) )
				{
					return ( result );
				}

				used	   = 0;
				assembling = 0;

				continue;
			}

			// So are the peer's AVRCP commands.
			if ( ( link->AVCTPRemoteCID ) && ( pdu->CID == BT_AVCTP_CID ) )
			{
				result = BT2_ServeAVCTP ( link, pdu->Data + BT_L2CAP_HEADER, pduLength, error );

				if ( ( result != BT_HCI_OK ) || ( link->Polling ) )
				{
					return ( result );
				}

				used	   = 0;
				assembling = 0;

				continue;
			}

			return ( BT_HCI_OK );
		}
	}

	return ( BT_HCI_INVALID_REPLY );
}

// --

enum BTHCIResult
BT2_ReadL2CAPWithTimeouts ( struct BTL2CAPLink * link, struct BTL2CAPPacket * pdu, uint32_t * reads, uint32_t retryLimit,
	struct BTHCIError * error )
{
	struct BTL2CAPReadWindow window;

	window.Now = 0;
	window.Timeouts = 0;
	window.TimeoutLimit = retryLimit;

	return ( BT2_ReadL2CAPWindow ( link, pdu, reads, &window, error ) );
}

// --

enum BTHCIResult
BT2_ReadL2CAP ( struct BTL2CAPLink * link, struct BTL2CAPPacket * pdu, uint32_t * reads, struct BTHCIError * error )
{
	return ( BT2_ReadL2CAPWithTimeouts ( link, pdu, reads, 6 + link->ExtraReadTimeouts, error ) );
}

// --
