
/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

// --

#include <stddef.h>
#include "bt2_sdp.h"

// --

// An audio sink often looks up the source's A2DP record before it answers
// AVDTP commands. This answers the peer's queries on the incoming SDP
// channel of an outgoing audio link with an A2DP Source record and, when
// the link takes AVRCP commands, an AVRCP Target record.

#define SDP_ERROR_RESPONSE				 0x01
#define SDP_SERVICE_SEARCH_REQUEST		 0x02
#define SDP_SERVICE_SEARCH_RESPONSE		 0x03
#define SDP_SERVICE_ATTR_REQUEST		 0x04
#define SDP_SERVICE_ATTR_RESPONSE		 0x05
#define SDP_SERVICE_SEARCH_ATTR_REQUEST	 0x06
#define SDP_SERVICE_SEARCH_ATTR_RESPONSE 0x07
#define SDP_HEADER_LENGTH				 5

#define SDP_INVALID_HANDLE		 0x0002
#define SDP_INVALID_SYNTAX		 0x0003
#define SDP_INVALID_PDU_SIZE	 0x0004
#define SDP_INVALID_CONTINUATION 0x0005

#define SDP_MAX_RANGES	  16
#define SDP_MAX_UUIDS	  12

// --

struct SDPAttribute
{
	uint16_t		ID;
	uint8_t			Length;
	const uint8_t * Value;
};

// --

static const uint8_t RecordHandle[]		= { 0x0a, 0x00, 0x01, 0x00, 0x00 };
static const uint8_t ServiceClasses[]	= { 0x35, 0x03, 0x19, 0x11, 0x0a }; // Audio Source.
static const uint8_t Protocols[]		= { 0x35, 0x10, 0x35, 0x06, 0x19, 0x01, 0x00, 0x09, 0x00, 0x19,
											0x35, 0x06, 0x19, 0x00, 0x19, 0x09, 0x01, 0x03 };
static const uint8_t BrowseGroups[]		= { 0x35, 0x03, 0x19, 0x10, 0x02 };
static const uint8_t Profiles[]			= { 0x35, 0x08, 0x35, 0x06, 0x19, 0x11, 0x0d, 0x09, 0x01, 0x03 };
static const uint8_t SupportedFeatures[] = { 0x09, 0x00, 0x01 }; // Player.

static const struct SDPAttribute AudioSource[] =
{
	{ 0x0000, sizeof ( RecordHandle ), RecordHandle },
	{ 0x0001, sizeof ( ServiceClasses ), ServiceClasses },
	{ 0x0004, sizeof ( Protocols ), Protocols },
	{ 0x0005, sizeof ( BrowseGroups ), BrowseGroups },
	{ 0x0009, sizeof ( Profiles ), Profiles },
	{ 0x0311, sizeof ( SupportedFeatures ), SupportedFeatures },
};

// Every UUID the record contains.
static const uint32_t AudioSourceUUIDs[] = { 0x110a, 0x0100, 0x0019, 0x1002, 0x110d };

// AVRCP 1.0 Target over AVCTP 1.0 on PSM 0x17, category 1 (player).
static const uint8_t TargetHandle[]	   = { 0x0a, 0x00, 0x01, 0x00, 0x01 };
static const uint8_t TargetClasses[]   = { 0x35, 0x03, 0x19, 0x11, 0x0c }; // A/V Remote Control Target.
static const uint8_t TargetProtocols[] = { 0x35, 0x10, 0x35, 0x06, 0x19, 0x01, 0x00, 0x09, 0x00, 0x17,
										   0x35, 0x06, 0x19, 0x00, 0x17, 0x09, 0x01, 0x00 };
static const uint8_t TargetProfiles[]  = { 0x35, 0x08, 0x35, 0x06, 0x19, 0x11, 0x0e, 0x09, 0x01, 0x00 };

static const struct SDPAttribute RemoteTarget[] =
{
	{ 0x0000, sizeof ( TargetHandle ), TargetHandle },
	{ 0x0001, sizeof ( TargetClasses ), TargetClasses },
	{ 0x0004, sizeof ( TargetProtocols ), TargetProtocols },
	{ 0x0005, sizeof ( BrowseGroups ), BrowseGroups },
	{ 0x0009, sizeof ( TargetProfiles ), TargetProfiles },
	{ 0x0311, sizeof ( SupportedFeatures ), SupportedFeatures },
};

static const uint32_t RemoteTargetUUIDs[] = { 0x110c, 0x0100, 0x0017, 0x1002, 0x110e };

// AVRCP 1.4 Controller over AVCTP 1.3, category 2 (monitor/amplifier): for absolute volume.
static const uint8_t ControllerHandle[]	   = { 0x0a, 0x00, 0x01, 0x00, 0x02 };
static const uint8_t ControllerClasses[]   = { 0x35, 0x06, 0x19, 0x11, 0x0e, 0x19, 0x11, 0x0f };
static const uint8_t ControllerProtocols[] = { 0x35, 0x10, 0x35, 0x06, 0x19, 0x01, 0x00, 0x09, 0x00, 0x17,
											   0x35, 0x06, 0x19, 0x00, 0x17, 0x09, 0x01, 0x03 };
static const uint8_t ControllerProfiles[]  = { 0x35, 0x08, 0x35, 0x06, 0x19, 0x11, 0x0e, 0x09, 0x01, 0x04 };
static const uint8_t ControllerFeatures[]  = { 0x09, 0x00, 0x02 }; // Monitor/amplifier.

static const struct SDPAttribute RemoteController[] =
{
	{ 0x0000, sizeof ( ControllerHandle ), ControllerHandle },
	{ 0x0001, sizeof ( ControllerClasses ), ControllerClasses },
	{ 0x0004, sizeof ( ControllerProtocols ), ControllerProtocols },
	{ 0x0005, sizeof ( BrowseGroups ), BrowseGroups },
	{ 0x0009, sizeof ( ControllerProfiles ), ControllerProfiles },
	{ 0x0311, sizeof ( ControllerFeatures ), ControllerFeatures },
};

static const uint32_t RemoteControllerUUIDs[] = { 0x110e, 0x110f, 0x0100, 0x0017, 0x1002 };

struct SDPRecord
{
	uint32_t					 Handle;
	const struct SDPAttribute *	 Attributes;
	uint32_t					 AttributeCount;
	const uint32_t *			 UUIDs;
	uint32_t					 UUIDCount;
};

#define COUNT(array) ( sizeof ( array ) / sizeof ( ( array )[0] ) )

static const struct SDPRecord Records[] =
{
	{ 0x00010000U, AudioSource, COUNT ( AudioSource ), AudioSourceUUIDs, COUNT ( AudioSourceUUIDs ) },
	{ 0x00010001U, RemoteTarget, COUNT ( RemoteTarget ), RemoteTargetUUIDs, COUNT ( RemoteTargetUUIDs ) },
	{ 0x00010002U, RemoteController, COUNT ( RemoteController ), RemoteControllerUUIDs, COUNT ( RemoteControllerUUIDs ) },
};

// The records this link offers: the AVRCP ones only when it takes AVRCP commands.
static uint32_t
RecordCount ( const struct BTL2CAPLink * link )
{
	return ( link->ServeAVCTP ? 3 : 1 );
}

static const uint8_t BaseUUID[12] = { 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0x80, 0x5f, 0x9b, 0x34, 0xfb };

// --

static uint32_t
ReadBE32 ( const uint8_t * data )
{
	return ( ( (uint32_t)data[0] << 24 ) | ( (uint32_t)data[1] << 16 ) | ( (uint32_t)data[2] << 8 ) | data[3] );
}

// --

// Reads a data element header. Returns 0 if it does not fit in the bytes left.
static int
ReadElement ( const uint8_t * data, uint32_t remaining, uint8_t * type, uint32_t * header, uint32_t * length )
{
	uint8_t size;

	if ( ! remaining )
	{
		return ( 0 );
	}

	*type = data[0] >> 3;
	size  = data[0] & 7;

	if ( ( *type == 0 ) && ( size == 0 ) )
	{
		*header = 1;
		*length = 0;
	}
	else if ( size < 5 )
	{
		*header = 1;
		*length = ( size == 0 ) ? 1 : ( size == 1 ) ? 2 : ( size == 2 ) ? 4 : ( size == 3 ) ? 8 : 16;
	}
	else if ( ( size == 5 ) && ( remaining >= 2 ) )
	{
		*header = 2;
		*length = data[1];
	}
	else if ( ( size == 6 ) && ( remaining >= 3 ) )
	{
		*header = 3;
		*length = BT_ReadBE16 ( data + 1 );
	}
	else if ( ( size == 7 ) && ( remaining >= 5 ) )
	{
		*header = 5;
		*length = ReadBE32 ( data + 1 );
	}
	else
	{
		return ( 0 );
	}

	return ( *length <= remaining - *header );
}

// --

// Reads a search pattern: a sequence of UUIDs, as 32-bit values.
static int
ReadPattern ( const uint8_t * data, uint32_t remaining, uint32_t * used, uint32_t * uuids, uint32_t * count )
{
	const uint8_t * item;
	uint32_t		header;
	uint32_t		length;
	uint32_t		left;
	uint32_t		uuid;
	uint32_t		index;
	uint8_t			type;

	if ( ( ! ReadElement ( data, remaining, &type, &header, &length ) ) || ( type != 6 ) )
	{
		return ( 0 );
	}

	*used  = header + length;
	item   = data + header;
	left   = length;
	*count = 0;

	while ( left )
	{
		if ( ( ! ReadElement ( item, left, &type, &header, &length ) ) || ( type != 3 ) )
		{
			return ( 0 );
		}

		if ( length == 2 )
		{
			uuid = BT_ReadBE16 ( item + 1 );
		}
		else if ( length == 4 )
		{
			uuid = ReadBE32 ( item + 1 );
		}
		else if ( length == 16 )
		{
			uuid = ReadBE32 ( item + 1 );

			for ( index = 0; index < sizeof ( BaseUUID ); index++ )
			{
				if ( item[5 + index] != BaseUUID[index] )
				{
					uuid = 0xffffffffU; // Not a Bluetooth base UUID: in no record.
				}
			}
		}
		else
		{
			return ( 0 );
		}

		if ( *count >= SDP_MAX_UUIDS )
		{
			return ( 0 );
		}

		uuids[( *count )++] = uuid;
		item += header + length;
		left -= header + length;
	}

	return ( *count != 0 );
}

// --

// A record matches a search pattern when it contains every UUID the pattern names.
static int
Matches ( const struct SDPRecord * record, const uint32_t * uuids, uint32_t count )
{
	uint32_t pattern;
	uint32_t index;
	int		 found;

	for ( pattern = 0; pattern < count; pattern++ )
	{
		found = 0;

		for ( index = 0; index < record->UUIDCount; index++ )
		{
			if ( record->UUIDs[index] == uuids[pattern] )
			{
				found = 1;
			}
		}

		if ( ! found )
		{
			return ( 0 );
		}
	}

	return ( 1 );
}

// --

// Reads a sequence of attribute IDs and ID ranges as first/last pairs.
static int
ReadAttributeList ( const uint8_t * data, uint32_t remaining, uint32_t * used, uint16_t * ranges, uint32_t * count )
{
	const uint8_t * item;
	uint32_t		header;
	uint32_t		length;
	uint32_t		left;
	uint8_t			type;

	if ( ( ! ReadElement ( data, remaining, &type, &header, &length ) ) || ( type != 6 ) )
	{
		return ( 0 );
	}

	*used  = header + length;
	*count = 0;
	item   = data + header;
	left   = length;

	while ( left )
	{
		if ( ( ! ReadElement ( item, left, &type, &header, &length ) ) || ( type != 1 ) || ( header != 1 )
			|| ( *count >= SDP_MAX_RANGES ) )
		{
			return ( 0 );
		}

		if ( length == 2 )
		{
			ranges[2 * *count]	   = BT_ReadBE16 ( item + 1 );
			ranges[2 * *count + 1] = BT_ReadBE16 ( item + 1 );
		}
		else if ( length == 4 )
		{
			ranges[2 * *count]	   = BT_ReadBE16 ( item + 1 );
			ranges[2 * *count + 1] = BT_ReadBE16 ( item + 3 );
		}
		else
		{
			return ( 0 );
		}

		( *count )++;
		item += header + length;
		left -= header + length;
	}

	return ( *count != 0 );
}

// --

// Writes the record's requested attributes as one sequence. Returns its size.
static uint32_t
WriteAttributes ( uint8_t * out, const struct SDPRecord * record, const uint16_t * ranges, uint32_t count )
{
	const struct SDPAttribute * Record = record->Attributes;

	uint32_t size;
	uint32_t attribute;
	uint32_t range;
	uint32_t byte;
	uint16_t id;
	int		 wanted;

	size = 2;

	for ( attribute = 0; attribute < record->AttributeCount; attribute++ )
	{
		id	   = Record[attribute].ID;
		wanted = 0;

		for ( range = 0; range < count; range++ )
		{
			if ( ( id >= ranges[2 * range] ) && ( id <= ranges[2 * range + 1] ) )
			{
				wanted = 1;
			}
		}

		if ( ! wanted )
		{
			continue;
		}

		out[size]	  = 0x09;
		out[size + 1] = id >> 8;
		out[size + 2] = id & 0xff;
		size += 3;

		for ( byte = 0; byte < Record[attribute].Length; byte++ )
		{
			out[size + byte] = Record[attribute].Value[byte];
		}

		size += Record[attribute].Length;
	}

	out[0] = 0x35;
	out[1] = size - 2;

	return ( size );
}

// --

static enum BTHCIResult
SendError ( struct BTL2CAPLink * link, const uint8_t * request, uint16_t code, struct BTHCIError * error )
{
	uint8_t reply[SDP_HEADER_LENGTH + 2];

	reply[0] = SDP_ERROR_RESPONSE;
	reply[1] = request[1];
	reply[2] = request[2];
	reply[3] = 0;
	reply[4] = 2;
	reply[5] = code >> 8;
	reply[6] = code & 0xff;

	return ( BT2_WriteL2CAP ( link, link->SDPRemoteCID, reply, sizeof ( reply ), error ) );
}

// --

// Sends part of an attribute response, from the offset in the request's
// continuation state, with a continuation state for the rest.
static enum BTHCIResult
SendAttributes ( struct BTL2CAPLink * link, const uint8_t * request, uint8_t code, const uint8_t * full, uint32_t size,
				 uint16_t limit, const uint8_t * continuation, struct BTHCIError * error )
{
	uint8_t	 reply[BT_L2CAP_MTU];
	uint32_t offset;
	uint32_t chunk;
	uint32_t length;
	uint32_t byte;

	offset = 0;

	if ( continuation[0] == 2 )
	{
		offset = BT_ReadBE16 ( continuation + 1 );
	}
	else if ( continuation[0] )
	{
		return ( SendError ( link, request, SDP_INVALID_CONTINUATION, error ) );
	}

	if ( offset >= size )
	{
		return ( SendError ( link, request, SDP_INVALID_CONTINUATION, error ) );
	}

	chunk = size - offset;

	if ( limit < 7 )
	{
		return ( SendError ( link, request, SDP_INVALID_SYNTAX, error ) );
	}

	if ( chunk > limit )
	{
		chunk = limit;
	}

	// Leave room for the header and a three-byte continuation state in the peer's MTU.
	if ( chunk > (uint32_t)link->SDPPeerMTU - SDP_HEADER_LENGTH - 2 - 3 )
	{
		chunk = link->SDPPeerMTU - SDP_HEADER_LENGTH - 2 - 3;
	}

	reply[0] = code;
	reply[1] = request[1];
	reply[2] = request[2];
	reply[5] = chunk >> 8;
	reply[6] = chunk & 0xff;
	length	 = SDP_HEADER_LENGTH + 2;

	for ( byte = 0; byte < chunk; byte++ )
	{
		reply[length + byte] = full[offset + byte];
	}

	length += chunk;
	offset += chunk;

	if ( offset < size )
	{
		reply[length]	  = 2;
		reply[length + 1] = offset >> 8;
		reply[length + 2] = offset & 0xff;
		length += 3;
	}
	else
	{
		reply[length] = 0;
		length += 1;
	}

	reply[3] = ( length - SDP_HEADER_LENGTH ) >> 8;
	reply[4] = ( length - SDP_HEADER_LENGTH ) & 0xff;

	return ( BT2_WriteL2CAP ( link, link->SDPRemoteCID, reply, length, error ) );
}

// --

enum BTHCIResult
BT2_ServeSDP ( struct BTL2CAPLink * link, const uint8_t * data, uint32_t length, struct BTHCIError * error )
{
	const struct SDPRecord * record;
	const uint8_t *			 parameters;
	uint8_t					 full[256];
	uint8_t					 reply[SDP_HEADER_LENGTH + 5 + 4 * COUNT ( Records )];
	uint16_t				 ranges[2 * SDP_MAX_RANGES];
	uint32_t				 uuids[SDP_MAX_UUIDS];
	uint32_t				 uuidCount;
	uint32_t				 remaining;
	uint32_t				 used;
	uint32_t				 count;
	uint32_t				 size;
	uint32_t				 index;
	uint32_t				 found;
	uint16_t				 limit;

	if ( length < SDP_HEADER_LENGTH )
	{
		return ( BT_HCI_OK );
	}

	if ( BT_ReadBE16 ( data + 3 ) != length - SDP_HEADER_LENGTH )
	{
		return ( SendError ( link, data, SDP_INVALID_PDU_SIZE, error ) );
	}

	parameters = data + SDP_HEADER_LENGTH;
	remaining  = length - SDP_HEADER_LENGTH;

	switch ( data[0] )
	{
		case SDP_SERVICE_SEARCH_REQUEST:
		{
			if ( ( ! ReadPattern ( parameters, remaining, &used, uuids, &uuidCount ) ) || ( remaining - used < 3 ) )
			{
				return ( SendError ( link, data, SDP_INVALID_SYNTAX, error ) );
			}

			limit = BT_ReadBE16 ( parameters + used );
			size  = SDP_HEADER_LENGTH + 4;
			found = 0;

			for ( index = 0; ( index < RecordCount ( link ) ) && ( found < limit ); index++ )
			{
				if ( Matches ( &Records[index], uuids, uuidCount ) )
				{
					reply[size]		= Records[index].Handle >> 24;
					reply[size + 1] = ( Records[index].Handle >> 16 ) & 0xff;
					reply[size + 2] = ( Records[index].Handle >> 8 ) & 0xff;
					reply[size + 3] = Records[index].Handle & 0xff;
					size += 4;
					found++;
				}
			}

			reply[0]	= SDP_SERVICE_SEARCH_RESPONSE;
			reply[1]	= data[1];
			reply[2]	= data[2];
			reply[5]	= 0;
			reply[6]	= found;
			reply[7]	= 0;
			reply[8]	= found;
			reply[size] = 0;
			size += 1;
			reply[3] = 0;
			reply[4] = size - SDP_HEADER_LENGTH;

			return ( BT2_WriteL2CAP ( link, link->SDPRemoteCID, reply, size, error ) );
		}

		case SDP_SERVICE_ATTR_REQUEST:
		{
			if ( remaining < 6 )
			{
				return ( SendError ( link, data, SDP_INVALID_SYNTAX, error ) );
			}

			record = NULL;

			for ( index = 0; index < RecordCount ( link ); index++ )
			{
				if ( ReadBE32 ( parameters ) == Records[index].Handle )
				{
					record = &Records[index];
				}
			}

			if ( ! record )
			{
				return ( SendError ( link, data, SDP_INVALID_HANDLE, error ) );
			}

			limit = BT_ReadBE16 ( parameters + 4 );

			if ( ( ! ReadAttributeList ( parameters + 6, remaining - 6, &used, ranges, &count ) )
				|| ( remaining - 6 - used < 1 ) || ( parameters[6 + used] > remaining - 7 - used ) )
			{
				return ( SendError ( link, data, SDP_INVALID_SYNTAX, error ) );
			}

			size = WriteAttributes ( full, record, ranges, count );

			return ( SendAttributes ( link, data, SDP_SERVICE_ATTR_RESPONSE, full, size, limit, parameters + 6 + used,
									  error ) );
		}

		case SDP_SERVICE_SEARCH_ATTR_REQUEST:
		{
			uint32_t pattern;

			if ( ( ! ReadPattern ( parameters, remaining, &pattern, uuids, &uuidCount ) ) || ( remaining - pattern < 2 ) )
			{
				return ( SendError ( link, data, SDP_INVALID_SYNTAX, error ) );
			}

			limit = BT_ReadBE16 ( parameters + pattern );

			if ( ( ! ReadAttributeList ( parameters + pattern + 2, remaining - pattern - 2, &used, ranges, &count ) )
				|| ( remaining - pattern - 2 - used < 1 )
				|| ( parameters[pattern + 2 + used] > remaining - pattern - 3 - used ) )
			{
				return ( SendError ( link, data, SDP_INVALID_SYNTAX, error ) );
			}

			// A list of attribute lists, one for each matching record.
			size = 2;

			for ( index = 0; index < RecordCount ( link ); index++ )
			{
				if ( Matches ( &Records[index], uuids, uuidCount ) )
				{
					size += WriteAttributes ( full + size, &Records[index], ranges, count );
				}
			}

			full[0] = 0x35;
			full[1] = size - 2;

			return ( SendAttributes ( link, data, SDP_SERVICE_SEARCH_ATTR_RESPONSE, full, size, limit,
									  parameters + pattern + 2 + used, error ) );
		}

		default:
		{
			return ( SendError ( link, data, SDP_INVALID_SYNTAX, error ) );
		}
	}
}

// --
