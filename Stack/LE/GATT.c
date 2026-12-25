/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

// --
// ATT client and HID-over-GATT discovery. See bt2_gatt.h.

#include "bt2_gatt.h"

// --

// ATT opcodes (Vol 3 Part F, 3.4)
#define ATT_ERROR			  0x01
#define ATT_MTU_REQ			  0x02
#define ATT_MTU_RSP			  0x03
#define ATT_FIND_INFO_REQ	  0x04
#define ATT_FIND_INFO_RSP	  0x05
#define ATT_READ_BY_TYPE_REQ  0x08
#define ATT_READ_BY_TYPE_RSP  0x09
#define ATT_READ_REQ		  0x0a
#define ATT_READ_RSP		  0x0b
#define ATT_READ_BLOB_REQ	  0x0c
#define ATT_READ_BLOB_RSP	  0x0d
#define ATT_READ_GROUP_REQ	  0x10
#define ATT_READ_GROUP_RSP	  0x11
#define ATT_WRITE_REQ		  0x12
#define ATT_WRITE_RSP		  0x13
#define ATT_WRITE_CMD		  0x52
#define ATT_NOTIFICATION	  0x1b
#define ATT_INDICATION		  0x1d
#define ATT_CONFIRMATION	  0x1e
#define ATT_COMMAND_FLAG	  0x40

#define ATT_ERR_REQUEST_NOT_SUPPORTED 0x06
#define ATT_ERR_ATTRIBUTE_NOT_FOUND	  0x0a

// GATT and HOGP UUIDs (Assigned Numbers)
#define UUID_PRIMARY_SERVICE  0x2800
#define UUID_CHARACTERISTIC	  0x2803
#define UUID_CCCD			  0x2902
#define UUID_REPORT_REFERENCE 0x2908
#define UUID_HID_SERVICE	  0x1812
#define UUID_REPORT_MAP		  0x2a4b
#define UUID_REPORT			  0x2a4d
#define UUID_PROTOCOL_MODE	  0x2a4e

#define RECEIVE_TRIES 40

// --

static uint16_t
Get16 ( const uint8_t * data )
{
	return ( (uint16_t)( data[0] | ( data[1] << 8 ) ) );
}

// --

static void
Put16 ( uint8_t * data, uint16_t value )
{
	data[0] = (uint8_t)value;
	data[1] = (uint8_t)( value >> 8 );
}

// --

int
BT2_ATTServePeer ( struct BTATTBearer * bearer, const uint8_t * pdu, uint32_t length, uint16_t * handle,
				   const uint8_t ** value, uint32_t * valueLength )
{
	uint8_t reply[5];

	if ( ! length )
	{
		return ( 0 );
	}

	if ( ( pdu[0] == ATT_NOTIFICATION ) || ( pdu[0] == ATT_INDICATION ) )
	{
		if ( length < 3 )
		{
			return ( 0 );
		}

		if ( pdu[0] == ATT_INDICATION )
		{
			reply[0] = ATT_CONFIRMATION;
			bearer->Send ( bearer->Context, reply, 1 );
		}

		*handle		 = Get16 ( &pdu[1] );
		*value		 = &pdu[3];
		*valueLength = length - 3;

		return ( 1 );
	}

	if ( pdu[0] == ATT_MTU_REQ )
	{
		reply[0] = ATT_MTU_RSP;
		Put16 ( &reply[1], BT_ATT_MTU );
		bearer->Send ( bearer->Context, reply, 3 );

		return ( 0 );
	}

	// Any other request: bt2 offers no attributes. Commands (bit 6) and
	// responses get no answer.
	if ( ( ! ( pdu[0] & ATT_COMMAND_FLAG ) ) && ( ( pdu[0] & 1 ) == 0 ) && ( pdu[0] != ATT_CONFIRMATION ) )
	{
		reply[0] = ATT_ERROR;
		reply[1] = pdu[0];
		Put16 ( &reply[2], length >= 3 ? Get16 ( &pdu[1] ) : 0 );
		reply[4] = ( ( pdu[0] == ATT_FIND_INFO_REQ ) || ( pdu[0] == ATT_READ_BY_TYPE_REQ ) || ( pdu[0] == ATT_READ_GROUP_REQ )
					 || ( pdu[0] == 0x06 ) )
			? ATT_ERR_ATTRIBUTE_NOT_FOUND
			: ATT_ERR_REQUEST_NOT_SUPPORTED;
		bearer->Send ( bearer->Context, reply, 5 );
	}

	return ( 0 );
}

// --

int32_t
BT2_ATTRequest ( struct BTATTBearer * bearer, const uint8_t * request, uint32_t requestLength, uint8_t * pdu,
				 uint32_t * length )
{
	const uint8_t * value;
	uint32_t		valueLength;
	uint32_t		tries;
	uint16_t		handle;
	int32_t			result;

	result = bearer->Send ( bearer->Context, request, requestLength );

	if ( result )
	{
		return ( result );
	}

	for ( tries = 0; tries < RECEIVE_TRIES; tries++ )
	{
		result = bearer->Receive ( bearer->Context, pdu, length );

		if ( result )
		{
			return ( result );
		}

		if ( ! *length )
		{
			continue;
		}

		// The response to this request: the next odd opcode, or an error
		// about it.
		if ( pdu[0] == request[0] + 1 )
		{
			return ( BT_HCI_OK );
		}

		if ( ( pdu[0] == ATT_ERROR ) && ( *length >= 5 ) && ( pdu[1] == request[0] ) )
		{
			bearer->ErrorHandle = Get16 ( &pdu[2] );
			bearer->ErrorCode	= pdu[4];

			return ( BT_ATT_ERROR_RESPONSE );
		}

		if ( BT2_ATTServePeer ( bearer, pdu, *length, &handle, &value, &valueLength ) && ( bearer->Notification ) )
		{
			bearer->Notification ( bearer->Context, handle, value, valueLength );
		}
	}

	return ( BT_HCI_INVALID_REPLY );
}

// --

static int32_t
ExchangeMTU ( struct BTATTBearer * bearer )
{
	uint8_t	 request[3];
	uint8_t	 pdu[BT_ATT_PDU_MAX];
	uint32_t length;
	uint16_t mtu;
	int32_t	 result;

	request[0] = ATT_MTU_REQ;
	Put16 ( &request[1], BT_ATT_MTU );

	result = BT2_ATTRequest ( bearer, request, 3, pdu, &length );

	if ( result == BT_ATT_ERROR_RESPONSE )
	{
		return ( BT_HCI_OK );	// stays at 23
	}

	if ( result )
	{
		return ( result );
	}

	if ( length >= 3 )
	{
		mtu			= Get16 ( &pdu[1] );
		mtu			= mtu < BT_ATT_MTU ? mtu : BT_ATT_MTU;
		bearer->MTU = mtu < 23 ? 23 : mtu;
	}

	return ( BT_HCI_OK );
}

// --

// The first HID service's handle range.
static int32_t
FindService ( struct BTATTBearer * bearer, struct BTHOGPDevice * device )
{
	uint8_t	 request[7];
	uint8_t	 pdu[BT_ATT_PDU_MAX];
	uint32_t length;
	uint32_t entry;
	uint32_t size;
	uint16_t start;
	uint16_t end;
	int32_t	 result;

	start = 1;

	while ( start )
	{
		request[0] = ATT_READ_GROUP_REQ;
		Put16 ( &request[1], start );
		Put16 ( &request[3], 0xffff );
		Put16 ( &request[5], UUID_PRIMARY_SERVICE );

		result = BT2_ATTRequest ( bearer, request, 7, pdu, &length );

		if ( result == BT_ATT_ERROR_RESPONSE )
		{
			break;	// no more services
		}

		if ( result )
		{
			return ( result );
		}

		size = length >= 2 ? pdu[1] : 0;

		if ( size < 6 )
		{
			return ( BT_HCI_INVALID_REPLY );
		}

		end = 0;

		for ( entry = 2; entry + size <= length; entry += size )
		{
			end = Get16 ( &pdu[entry + 2] );

			// handle, end group handle, 16-bit service UUID
			if ( ( size == 6 ) && ( Get16 ( &pdu[entry + 4] ) == UUID_HID_SERVICE ) )
			{
				device->ServiceStart = Get16 ( &pdu[entry] );
				device->ServiceEnd	 = end;

				return ( BT_HCI_OK );
			}
		}

		start = end == 0xffff ? 0 : end + 1;
	}

	return ( BT_HCI_UNSUPPORTED );
}

// --

// The service's characteristics: report map, reports, protocol mode.
// Characteristic declarations: handle, properties, value handle, UUID.
static int32_t
FindCharacteristics ( struct BTATTBearer * bearer, struct BTHOGPDevice * device )
{
	uint8_t	 request[7];
	uint8_t	 pdu[BT_ATT_PDU_MAX];
	uint32_t length;
	uint32_t entry;
	uint32_t size;
	uint16_t start;
	uint16_t handle;
	uint16_t value;
	uint16_t uuid;
	int32_t	 result;
	int32_t	 last;

	start = device->ServiceStart;
	last  = -1;		// the report whose characteristic is still open

	while ( start <= device->ServiceEnd )
	{
		request[0] = ATT_READ_BY_TYPE_REQ;
		Put16 ( &request[1], start );
		Put16 ( &request[3], device->ServiceEnd );
		Put16 ( &request[5], UUID_CHARACTERISTIC );

		result = BT2_ATTRequest ( bearer, request, 7, pdu, &length );

		if ( result == BT_ATT_ERROR_RESPONSE )
		{
			break;
		}

		if ( result )
		{
			return ( result );
		}

		size = length >= 2 ? pdu[1] : 0;

		if ( size < 7 )
		{
			return ( BT_HCI_INVALID_REPLY );
		}

		handle = start;

		for ( entry = 2; entry + size <= length; entry += size )
		{
			handle = Get16 ( &pdu[entry] );
			value  = Get16 ( &pdu[entry + 3] );
			uuid   = size == 7 ? Get16 ( &pdu[entry + 5] ) : 0;	// 128-bit UUIDs are not HOGP's

			// a characteristic ends where the next one's declaration starts
			if ( last >= 0 )
			{
				device->Reports[last].End = handle - 1;
				last					  = -1;
			}

			if ( uuid == UUID_REPORT_MAP )
			{
				device->ReportMapHandle = value;
			}
			else if ( uuid == UUID_PROTOCOL_MODE )
			{
				device->ProtocolModeHandle = value;
			}
			else if ( ( uuid == UUID_REPORT ) && ( device->ReportCount < BT_HOGP_REPORTS ) )
			{
				device->Reports[device->ReportCount].Handle = value;
				device->Reports[device->ReportCount].CCCD	= 0;
				device->Reports[device->ReportCount].ID		= 0;
				device->Reports[device->ReportCount].Type	= 0;
				device->Reports[device->ReportCount].End	= device->ServiceEnd;
				last										= (int32_t)device->ReportCount;
				device->ReportCount++;
			}
		}

		if ( handle >= device->ServiceEnd )
		{
			break;
		}

		start = handle + 1;
	}

	return ( device->ReportMapHandle ? BT_HCI_OK : BT_HCI_UNSUPPORTED );
}

// --

static int32_t
ReadValue ( struct BTATTBearer * bearer, uint16_t handle, uint8_t * value, uint32_t capacity, uint32_t * total )
{
	uint8_t	 request[5];
	uint8_t	 pdu[BT_ATT_PDU_MAX];
	uint32_t length;
	uint32_t byte;
	int32_t	 result;

	*total = 0;

	for ( ;; )
	{
		// Read, then Read Blob from where it stopped (Vol 3 Part G, 4.8.3)
		request[0] = *total ? ATT_READ_BLOB_REQ : ATT_READ_REQ;
		Put16 ( &request[1], handle );
		Put16 ( &request[3], (uint16_t)*total );

		result = BT2_ATTRequest ( bearer, request, *total ? 5 : 3, pdu, &length );

		if ( ( result == BT_ATT_ERROR_RESPONSE ) && ( *total ) )
		{
			return ( BT_HCI_OK );	// e.g. Invalid Offset at the exact end
		}

		if ( result )
		{
			return ( result );
		}

		for ( byte = 1; ( byte < length ) && ( *total < capacity ); byte++ )
		{
			value[( *total )++] = pdu[byte];
		}

		// A response shorter than MTU - 1 is the last part.
		if ( ( length - 1 < (uint32_t)bearer->MTU - 1 ) || ( *total >= capacity ) )
		{
			return ( BT_HCI_OK );
		}
	}
}

// --

// Each report's descriptors, between its value handle and the next
// characteristic: Report Reference (ID and type) and CCCD.
static int32_t
FindDescriptors ( struct BTATTBearer * bearer, struct BTHOGPDevice * device )
{
	struct BTHOGPReport *report;

	uint8_t	 request[5];
	uint8_t	 pdu[BT_ATT_PDU_MAX];
	uint8_t	 reference[2];
	uint32_t length;
	uint32_t index;
	uint32_t entry;
	uint32_t got;
	uint16_t end;
	uint16_t start;
	uint16_t handle;
	uint16_t uuid;
	int32_t	 result;

	for ( index = 0; index < device->ReportCount; index++ )
	{
		report = &device->Reports[index];
		end	   = report->End;
		start  = report->Handle + 1;

		while ( start <= end )
		{
			request[0] = ATT_FIND_INFO_REQ;
			Put16 ( &request[1], start );
			Put16 ( &request[3], end );

			result = BT2_ATTRequest ( bearer, request, 5, pdu, &length );

			if ( result == BT_ATT_ERROR_RESPONSE )
			{
				break;
			}

			if ( result )
			{
				return ( result );
			}

			if ( ( length < 2 ) || ( pdu[1] != 1 ) )
			{
				break;	// 128-bit UUIDs only: nothing of ours
			}

			handle = start;

			for ( entry = 2; entry + 4 <= length; entry += 4 )
			{
				handle = Get16 ( &pdu[entry] );
				uuid   = Get16 ( &pdu[entry + 2] );

				if ( uuid == UUID_CCCD )
				{
					report->CCCD = handle;
				}
				else if ( uuid == UUID_REPORT_REFERENCE )
				{
					result = ReadValue ( bearer, handle, reference, sizeof ( reference ), &got );

					if ( result )
					{
						return ( result );
					}

					if ( got == 2 )
					{
						report->ID	 = reference[0];
						report->Type = reference[1];
					}
				}
			}

			if ( handle >= end )
			{
				break;
			}

			start = handle + 1;
		}
	}

	return ( BT_HCI_OK );
}

// --

int32_t
BT2_DiscoverHOGP ( struct BTATTBearer * bearer, struct BTHOGPDevice * device )
{
	int32_t result;

	device->ServiceStart	   = 0;
	device->ServiceEnd		   = 0;
	device->ReportMapHandle	   = 0;
	device->ProtocolModeHandle = 0;
	device->ReportCount		   = 0;
	device->MapLength		   = 0;

	if ( bearer->MTU < 23 )
	{
		bearer->MTU = 23;
	}

	result = ExchangeMTU ( bearer );

	if ( ! result )
	{
		result = FindService ( bearer, device );
	}

	if ( ! result )
	{
		result = FindCharacteristics ( bearer, device );
	}

	if ( ! result )
	{
		result = FindDescriptors ( bearer, device );
	}

	if ( ! result )
	{
		result = ReadValue ( bearer, device->ReportMapHandle, device->Map, sizeof ( device->Map ), &device->MapLength );
	}

	if ( ( ! result ) && ( ! BT2_ParseReportMap ( &device->Parsed, device->Map, device->MapLength ) ) )
	{
		result = BT_HCI_INVALID_REPLY;
	}

	return ( result );
}

// --

int32_t
BT2_SubscribeHOGP ( struct BTATTBearer * bearer, struct BTHOGPDevice * device )
{
	uint8_t	 request[5];
	uint8_t	 pdu[BT_ATT_PDU_MAX];
	uint32_t length;
	uint32_t index;
	int32_t	 result;

	// Report mode, in case the device starts in boot mode (HIDS 3.4).
	if ( device->ProtocolModeHandle )
	{
		request[0] = ATT_WRITE_CMD;
		Put16 ( &request[1], device->ProtocolModeHandle );
		request[3] = 1;

		result = bearer->Send ( bearer->Context, request, 4 );

		if ( result )
		{
			return ( result );
		}
	}

	for ( index = 0; index < device->ReportCount; index++ )
	{
		if ( ( device->Reports[index].Type != 1 ) || ( ! device->Reports[index].CCCD ) )
		{
			continue;
		}

		request[0] = ATT_WRITE_REQ;
		Put16 ( &request[1], device->Reports[index].CCCD );
		Put16 ( &request[3], 0x0001 );	// notifications

		result = BT2_ATTRequest ( bearer, request, 5, pdu, &length );

		if ( result )
		{
			return ( result );
		}
	}

	return ( BT_HCI_OK );
}

// --

uint32_t
BT2_HOGPTranslate ( const struct BTHOGPDevice * device, uint16_t handle, const uint8_t * value, uint32_t length,
					struct BTHIDReport out[3] )
{
	uint32_t index;

	for ( index = 0; index < device->ReportCount; index++ )
	{
		if ( ( device->Reports[index].Handle == handle ) && ( device->Reports[index].Type == 1 ) )
		{
			// HOGP sends the report without its ID; the Report Reference
			// says which one it is.
			return ( BT2_TranslateReport ( &device->Parsed, device->Parsed.UsesIDs ? device->Reports[index].ID : 0,
										   value, length, out ) );
		}
	}

	return ( 0 );
}

// --
