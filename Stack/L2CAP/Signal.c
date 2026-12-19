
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

enum BTHCIResult
BT2_WriteSignal ( struct BTL2CAPLink * link, uint8_t code, uint8_t id, const uint8_t * data, uint8_t length,
				  struct BTHCIError * error )
{
	uint8_t	 signal[BT_L2CAP_SIGNAL_HEADER + 255];
	uint32_t byte;

	signal[0] = code;
	signal[1] = id;
	signal[2] = length;
	signal[3] = 0;

	for ( byte = 0; byte < length; byte++ )
	{
		signal[BT_L2CAP_SIGNAL_HEADER + byte] = data[byte];
	}

	return ( BT2_WriteL2CAP ( link, BT_L2CAP_SIGNAL_CID, signal, BT_L2CAP_SIGNAL_HEADER + length, error ) );
}

// --

int
BT2_DecodeSignal ( const uint8_t ** cursor, uint32_t * remaining, struct BTL2CAPSignal * signal )
{
	uint16_t length;

	if ( *remaining < BT_L2CAP_SIGNAL_HEADER )
	{
		return ( 0 );
	}

	length = BT_ReadLE16 ( *cursor + 2 );

	if ( length > *remaining - BT_L2CAP_SIGNAL_HEADER )
	{
		return ( 0 );
	}

	signal->Code   = ( *cursor )[0];
	signal->ID	   = ( *cursor )[1];
	signal->Length = length;
	signal->Data   = *cursor + BT_L2CAP_SIGNAL_HEADER;
	*cursor += BT_L2CAP_SIGNAL_HEADER + length;
	*remaining -= BT_L2CAP_SIGNAL_HEADER + length;

	return ( 1 );
}

// --

#define SDP_CONFIG_ID 0x70

// --

static enum BTHCIResult
AcceptSDP ( struct BTL2CAPLink * link, const struct BTL2CAPSignal * signal, struct BTHCIError * error )
{
	enum BTHCIResult result;

	uint8_t response[8];
	uint8_t request[4];

	link->SDPRemoteCID = BT_ReadLE16 ( signal->Data + 2 );
	link->SDPPeerMTU   = BT_L2CAP_MTU;
	response[0]		   = BT_SDP_SERVER_CID & 0xff;
	response[1]		   = BT_SDP_SERVER_CID >> 8;
	response[2]		   = signal->Data[2];
	response[3]		   = signal->Data[3];
	response[4]		   = 0; // Connection successful.
	response[5]		   = 0;
	response[6]		   = 0;
	response[7]		   = 0;

	result = BT2_WriteSignal ( link, 0x03, signal->ID, response, sizeof ( response ), error );

	if ( result != BT_HCI_OK )
	{
		return ( result );
	}

	// Our side of the configuration: no options, so the default MTU of 672.
	request[0] = signal->Data[2];
	request[1] = signal->Data[3];
	request[2] = 0;
	request[3] = 0;

	return ( BT2_WriteSignal ( link, 0x04, SDP_CONFIG_ID, request, sizeof ( request ), error ) );
}

// --

static enum BTHCIResult
ConfigureSDP ( struct BTL2CAPLink * link, const struct BTL2CAPSignal * signal, struct BTHCIError * error )
{
	enum BTHCIResult result;

	uint8_t	 response[6];
	uint16_t audioMTU;

	// The link's PeerMTU belongs to the audio channels: keep the SDP channel's apart.
	audioMTU	  = link->PeerMTU;
	link->PeerMTU = BT_L2CAP_MTU;

	result = BT2_ConfigurePeer ( link, signal, link->SDPRemoteCID, error );

	link->SDPPeerMTU = link->PeerMTU;
	link->PeerMTU	 = audioMTU;

	if ( ( result == BT_HCI_UNSUPPORTED ) || ( result == BT_HCI_INVALID_REPLY ) )
	{
		// Refuse what we cannot follow instead of ending the audio link.
		response[0] = link->SDPRemoteCID & 0xff;
		response[1] = link->SDPRemoteCID >> 8;
		response[2] = 0;
		response[3] = 0;
		response[4] = 2; // Rejected.
		response[5] = 0;
		link->SDPPeerMTU = BT_L2CAP_MTU;

		return ( BT2_WriteSignal ( link, 0x05, signal->ID, response, sizeof ( response ), error ) );
	}

	return ( result );
}

// --

enum BTHCIResult
BT2_ServiceSignal ( struct BTL2CAPLink * link, const struct BTL2CAPSignal * signal, struct BTHCIError * error )
{
	uint8_t response[8];
	uint8_t length;

	if ( ! signal->ID )
	{
		return ( BT_HCI_OK );
	}

	// An audio link accepts the peer's SDP channel: sinks look up the source's record.
	if ( ( signal->Code == 0x02 ) && ( signal->Length == 4 ) && ( link->ServeSDP ) && ( ! link->SDPRemoteCID )
		&& ( BT_ReadLE16 ( signal->Data ) == BT_SDP_PSM ) && ( BT_ReadLE16 ( signal->Data + 2 ) >= 0x0040 ) )
	{
		return ( AcceptSDP ( link, signal, error ) );
	}

	if ( ( signal->Code == 0x04 ) && ( signal->Length >= 4 ) && ( link->SDPRemoteCID )
		&& ( BT_ReadLE16 ( signal->Data ) == BT_SDP_SERVER_CID ) )
	{
		return ( ConfigureSDP ( link, signal, error ) );
	}

	if ( ( signal->Code == 0x06 ) && ( signal->Length == 4 ) && ( link->SDPRemoteCID )
		&& ( BT_ReadLE16 ( signal->Data ) == BT_SDP_SERVER_CID )
		&& ( BT_ReadLE16 ( signal->Data + 2 ) == link->SDPRemoteCID ) )
	{
		link->SDPRemoteCID = 0;

		return ( BT2_WriteSignal ( link, 0x07, signal->ID, signal->Data, 4, error ) );
	}

	// The outgoing profiles do not listen for other incoming L2CAP channels.
	if ( ( signal->Code == 0x02 ) && ( signal->Length == 4 ) )
	{
		response[0] = 0;
		response[1] = 0;
		response[2] = signal->Data[2];
		response[3] = signal->Data[3];
		response[4] = 2; // PSM not supported.
		response[5] = 0;
		response[6] = 0;
		response[7] = 0;

		return ( BT2_WriteSignal ( link, 0x03, signal->ID, response, sizeof ( response ), error ) );
	}

	if ( ( signal->Code == 0x0a ) && ( signal->Length == 2 ) )
	{
		response[0] = signal->Data[0];
		response[1] = signal->Data[1];
		response[2] = 1; // Information type not supported.
		response[3] = 0;
		length		= 4;

		if ( BT_ReadLE16 ( signal->Data ) == 2 )
		{
			// Extended features mask zero advertises Basic Mode only.
			response[2] = 0;
			response[4] = 0;
			response[5] = 0;
			response[6] = 0;
			response[7] = 0;
			length		= 8;
		}

		return ( BT2_WriteSignal ( link, 0x0b, signal->ID, response, length, error ) );
	}

	if ( signal->Code == 0x08 )
	{
		return ( BT2_WriteSignal ( link, 0x09, signal->ID, NULL, 0, error ) );
	}

	return ( BT_HCI_OK );
}

// --
