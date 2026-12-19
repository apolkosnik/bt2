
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

// Our configuration requests on the channels we accept. OpenChannel uses 1 to 0x6f.
#define SDP_CONFIG_ID	0x70
#define AVCTP_CONFIG_ID 0x71

// --

// A channel the peer opens to us on an outgoing link: SDP or AVCTP.
struct ServedChannel
{
	uint16_t   PSM;
	uint16_t   LocalCID;
	uint8_t	   ConfigID;
	uint8_t	   Wanted;
	uint16_t * RemoteCID;
	uint16_t * PeerMTU;
};

// --

static int
FindChannel ( struct BTL2CAPLink * link, int byPSM, uint16_t value, struct ServedChannel * channel )
{
	channel->PSM	   = BT_SDP_PSM;
	channel->LocalCID  = BT_SDP_SERVER_CID;
	channel->ConfigID  = SDP_CONFIG_ID;
	channel->Wanted	   = link->ServeSDP;
	channel->RemoteCID = &link->SDPRemoteCID;
	channel->PeerMTU   = &link->SDPPeerMTU;

	if ( byPSM ? ( value == BT_SDP_PSM ) : ( value == BT_SDP_SERVER_CID ) )
	{
		return ( 1 );
	}

	channel->PSM	   = BT_AVCTP_PSM;
	channel->LocalCID  = BT_AVCTP_CID;
	channel->ConfigID  = AVCTP_CONFIG_ID;
	channel->Wanted	   = link->ServeAVCTP;
	channel->RemoteCID = &link->AVCTPRemoteCID;
	channel->PeerMTU   = &link->AVCTPPeerMTU;

	return ( byPSM ? ( value == BT_AVCTP_PSM ) : ( value == BT_AVCTP_CID ) );
}

// --

static enum BTHCIResult
AcceptChannel ( struct BTL2CAPLink * link, const struct BTL2CAPSignal * signal, struct ServedChannel * channel,
				struct BTHCIError * error )
{
	enum BTHCIResult result;

	uint8_t response[8];
	uint8_t request[4];

	*channel->RemoteCID = BT_ReadLE16 ( signal->Data + 2 );
	*channel->PeerMTU	= BT_L2CAP_MTU;

	if ( channel->LocalCID == BT_AVCTP_CID )
	{
		link->AVCTPConfigured = 0;
		link->VolumeState	  = BT_VOLUME_NONE;
	}
	response[0]			= channel->LocalCID & 0xff;
	response[1]			= channel->LocalCID >> 8;
	response[2]			= signal->Data[2];
	response[3]			= signal->Data[3];
	response[4]			= 0; // Connection successful.
	response[5]			= 0;
	response[6]			= 0;
	response[7]			= 0;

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

	return ( BT2_WriteSignal ( link, 0x04, channel->ConfigID, request, sizeof ( request ), error ) );
}

// --

static enum BTHCIResult
ConfigureChannel ( struct BTL2CAPLink * link, const struct BTL2CAPSignal * signal, struct ServedChannel * channel,
				   struct BTHCIError * error )
{
	enum BTHCIResult result;

	uint8_t	 response[6];
	uint16_t audioMTU;

	// The link's PeerMTU belongs to the audio channels: keep this channel's apart.
	audioMTU	  = link->PeerMTU;
	link->PeerMTU = BT_L2CAP_MTU;

	result = BT2_ConfigurePeer ( link, signal, *channel->RemoteCID, error );

	*channel->PeerMTU = link->PeerMTU;
	link->PeerMTU	  = audioMTU;

	if ( ( result == BT_HCI_UNSUPPORTED ) || ( result == BT_HCI_INVALID_REPLY ) )
	{
		// Refuse what we cannot follow instead of ending the audio link.
		response[0]		  = *channel->RemoteCID & 0xff;
		response[1]		  = *channel->RemoteCID >> 8;
		response[2]		  = 0;
		response[3]		  = 0;
		response[4]		  = 2; // Rejected.
		response[5]		  = 0;
		*channel->PeerMTU = BT_L2CAP_MTU;

		return ( BT2_WriteSignal ( link, 0x05, signal->ID, response, sizeof ( response ), error ) );
	}

	return ( result );
}

// --

void
BT2_ClearLinkServices ( struct BTL2CAPLink * link )
{
	link->SDPRemoteCID	 = 0;
	link->SDPPeerMTU	 = BT_L2CAP_MTU;
	link->ServeSDP		 = 0;
	link->AVCTPRemoteCID = 0;
	link->AVCTPPeerMTU	 = BT_L2CAP_MTU;
	link->ServeAVCTP	 = 0;
	link->Polling		 = 0;
	link->PollACLChunk	 = NULL;
	link->PendingChunk	 = NULL;
	link->PendingLength	 = 0;
	link->KeyContext	 = NULL;
	link->Key			 = NULL;
	link->AVCTPConfigured = 0;
	link->AVCTPLabel	 = 0;
	link->VolumeState	 = BT_VOLUME_NONE;
	link->Volume		 = NULL;
	link->PendingVolume	 = NULL;
}

// --

enum BTHCIResult
BT2_ServiceSignal ( struct BTL2CAPLink * link, const struct BTL2CAPSignal * signal, struct BTHCIError * error )
{
	struct ServedChannel channel;

	uint8_t response[8];
	uint8_t length;

	if ( ! signal->ID )
	{
		return ( BT_HCI_OK );
	}

	// An audio link accepts the peer's SDP channel, since sinks look up the
	// source's record, and its AVRCP channel, for the headphones' buttons.
	if ( ( signal->Code == 0x02 ) && ( signal->Length == 4 )
		&& ( FindChannel ( link, 1, BT_ReadLE16 ( signal->Data ), &channel ) ) && ( channel.Wanted )
		&& ( ! *channel.RemoteCID ) && ( BT_ReadLE16 ( signal->Data + 2 ) >= 0x0040 ) )
	{
		return ( AcceptChannel ( link, signal, &channel, error ) );
	}

	if ( ( signal->Code == 0x04 ) && ( signal->Length >= 4 )
		&& ( FindChannel ( link, 0, BT_ReadLE16 ( signal->Data ), &channel ) ) && ( *channel.RemoteCID ) )
	{
		enum BTHCIResult result;

		result = ConfigureChannel ( link, signal, &channel, error );

		if ( ( result == BT_HCI_OK ) && ( channel.LocalCID == BT_AVCTP_CID ) )
		{
			link->AVCTPConfigured |= 2;
		}

		return ( result );
	}

	// The peer's answer to our configuration of the AVCTP channel.
	if ( ( signal->Code == 0x05 ) && ( signal->ID == AVCTP_CONFIG_ID ) && ( signal->Length >= 6 )
		&& ( link->AVCTPRemoteCID ) )
	{
		if ( BT_ReadLE16 ( signal->Data + 4 ) == 0 )
		{
			link->AVCTPConfigured |= 1;
		}

		return ( BT_HCI_OK );
	}

	if ( ( signal->Code == 0x06 ) && ( signal->Length == 4 )
		&& ( FindChannel ( link, 0, BT_ReadLE16 ( signal->Data ), &channel ) ) && ( *channel.RemoteCID )
		&& ( BT_ReadLE16 ( signal->Data + 2 ) == *channel.RemoteCID ) )
	{
		*channel.RemoteCID = 0;

		if ( channel.LocalCID == BT_AVCTP_CID )
		{
			link->AVCTPConfigured = 0;
			link->VolumeState	  = BT_VOLUME_NONE;
		}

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
