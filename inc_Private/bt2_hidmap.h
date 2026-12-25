/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

#ifndef BT2_HIDMAP_H
#define BT2_HIDMAP_H

// --
// HID report protocol: a device's report descriptor (its "report map" in
// HID over GATT) says where each control sits in its input reports. The
// parser keeps the input fields that bt2 turns into Amiga input; the
// translator turns one input report into bt2's report forms:
//  - BT_HID_BOOT_KEYBOARD: modifiers, 0, six key usages (boot layout);
//  - BT_HID_POINTER: buttons, then X, Y, wheel and pan as 16-bit LE;
//  - BT_HID_CONSUMER: up to four pressed consumer usages, 16-bit LE.
// Written from the USB Device Class Definition for HID 1.11 (section 6.2.2,
// report descriptor items) and the HID Usage Tables.

#include <stdint.h>

#include "Bluetooth.h"

// --

#define BT_HID_FIELDS_MAX	 48
#define BT_HID_FIELD_USAGES	 8

#define BT_HID_FIELD_VARIABLE 0x01
#define BT_HID_FIELD_RELATIVE 0x02
#define BT_HID_FIELD_SIGNED	  0x04

struct BTHIDField
{
	uint8_t	 ReportID;
	uint8_t	 Flags;
	uint8_t	 Size;			  // bits per value, 1 to 32
	uint8_t	 Count;			  // values
	uint16_t Offset;		  // first bit, after the report ID byte
	uint8_t	 UsageCount;	  // listed usages; 0 = the range below
	uint16_t UsagePage;
	uint32_t Usages[BT_HID_FIELD_USAGES];	// page << 16 | usage
	uint32_t UsageMin;
	uint32_t UsageMax;
	int32_t	 LogicalMin;
	int32_t	 LogicalMax;
};

struct BTHIDReportMap
{
	uint32_t		  Count;
	uint8_t			  UsesIDs;		// reports start with a report ID byte
	uint8_t			  Truncated;	// more fields than BT_HID_FIELDS_MAX
	struct BTHIDField Fields[BT_HID_FIELDS_MAX];
};

// Parse a report descriptor. Returns 0 if it is malformed.
int BT2_ParseReportMap( struct BTHIDReportMap *map, const uint8_t *descriptor, uint32_t length );

// Translate one input report: id is its report ID (0 when the map uses
// none) and data the bytes after it. Fills up to three reports and
// returns how many.
uint32_t BT2_TranslateReport( const struct BTHIDReportMap *map, uint8_t id, const uint8_t *data, uint32_t length,
	struct BTHIDReport out[3] );

#endif
