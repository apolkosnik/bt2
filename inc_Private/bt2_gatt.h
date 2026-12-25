/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

#ifndef BT2_GATT_H
#define BT2_GATT_H

// --
// An ATT client and the GATT discovery of a HID service (HID over GATT
// Profile 1.0, HID Service 1.0), over a bearer that sends and receives
// whole ATT PDUs. Written from the Core Specification, Vol 3 Part F (ATT)
// and Part G (GATT).

#include <stdint.h>

#include "bt2_hidmap.h"

// --

#define BT_ATT_MTU		  185	// what bt2 asks for
#define BT_ATT_PDU_MAX	  ( BT_ATT_MTU )
#define BT_HOGP_REPORTS	  12
#define BT_HOGP_MAP_MAX	  1024

// Results besides BT_HCI_OK and the bearer's own
#define BT_ATT_ERROR_RESPONSE 0x1000
#define BT_ATT_ERROR_INSUFFICIENT_AUTHENTICATION 0x05
#define BT_ATT_ERROR_INSUFFICIENT_ENCRYPTION	 0x0f

struct BTATTBearer
{
	void *Context;
	// Send one ATT PDU. Returns 0 (BT_HCI_OK) or a bt2 result.
	int32_t ( *Send )( void *context, const uint8_t *pdu, uint32_t length );
	// Receive the next ATT PDU, waiting up to the bearer's own timeout.
	// Returns 0 or a bt2 result; a timeout is BT_HCI_READ_ERROR.
	int32_t ( *Receive )( void *context, uint8_t *pdu, uint32_t *length );
	// Optional: a notification that arrived while waiting for a response.
	void ( *Notification )( void *context, uint16_t handle, const uint8_t *value, uint32_t length );
	uint16_t MTU;			// agreed ATT MTU (23 until exchanged)
	uint8_t	 ErrorCode;		// the last ATT Error Response's code
	uint16_t ErrorHandle;
};

struct BTHOGPReport
{
	uint16_t Handle;		// value handle
	uint16_t End;			// last handle of its characteristic
	uint16_t CCCD;			// client characteristic configuration, or 0
	uint8_t	 ID;			// from the Report Reference descriptor
	uint8_t	 Type;			// 1 input, 2 output, 3 feature
};

struct BTHOGPDevice
{
	uint16_t			  ServiceStart;
	uint16_t			  ServiceEnd;
	uint16_t			  ReportMapHandle;
	uint16_t			  ProtocolModeHandle;
	uint32_t			  ReportCount;
	struct BTHOGPReport	  Reports[BT_HOGP_REPORTS];
	uint32_t			  MapLength;
	uint8_t				  Map[BT_HOGP_MAP_MAX];
	struct BTHIDReportMap Parsed;
};

// One request and its response, answering the peer's own requests and
// passing notifications on meanwhile. Returns BT_HCI_OK with the response
// in pdu, or BT_ATT_ERROR_RESPONSE with bearer->ErrorCode set.
int32_t BT2_ATTRequest( struct BTATTBearer *bearer, const uint8_t *request, uint32_t requestLength,
	uint8_t *pdu, uint32_t *length );

// Exchange MTU, then find the first HID service and everything HOGP needs
// from it; read and parse its report map. Fills device.
int32_t BT2_DiscoverHOGP( struct BTATTBearer *bearer, struct BTHOGPDevice *device );

// Turn on notifications for every input report.
int32_t BT2_SubscribeHOGP( struct BTATTBearer *bearer, struct BTHOGPDevice *device );

// Answer a PDU the peer sent that is not a response (requests, indications).
// Returns 1 if it was a notification, with handle and value set.
int BT2_ATTServePeer( struct BTATTBearer *bearer, const uint8_t *pdu, uint32_t length, uint16_t *handle,
	const uint8_t **value, uint32_t *valueLength );

// The report a notification on handle carries, translated; returns how many.
uint32_t BT2_HOGPTranslate( const struct BTHOGPDevice *device, uint16_t handle, const uint8_t *value,
	uint32_t length, struct BTHIDReport out[3] );

#endif
