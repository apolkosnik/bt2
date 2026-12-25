/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

// --

#include <stddef.h>

#include "bt2_hidmap.h"

// --

// Item tags (HID 1.11, 6.2.2.4 to 6.2.2.8)
#define MAIN_INPUT			0x8
#define MAIN_OUTPUT			0x9
#define MAIN_COLLECTION		0xa
#define MAIN_FEATURE		0xb
#define MAIN_END_COLLECTION 0xc

#define GLOBAL_USAGE_PAGE	0x0
#define GLOBAL_LOGICAL_MIN	0x1
#define GLOBAL_LOGICAL_MAX	0x2
#define GLOBAL_REPORT_SIZE	0x7
#define GLOBAL_REPORT_ID	0x8
#define GLOBAL_REPORT_COUNT 0x9
#define GLOBAL_PUSH			0xa
#define GLOBAL_POP			0xb

#define LOCAL_USAGE		0x0
#define LOCAL_USAGE_MIN 0x1
#define LOCAL_USAGE_MAX 0x2

#define INPUT_CONSTANT 0x01
#define INPUT_VARIABLE 0x02
#define INPUT_RELATIVE 0x04

// Usage pages and usages (HID Usage Tables)
#define PAGE_DESKTOP  0x01
#define PAGE_KEYBOARD 0x07
#define PAGE_BUTTON	  0x09
#define PAGE_CONSUMER 0x0c

#define DESKTOP_X	  0x30
#define DESKTOP_Y	  0x31
#define DESKTOP_WHEEL 0x38
#define CONSUMER_PAN  0x238

#define STACK_DEPTH	 4
#define REPORTS_MAX	 16

// --

struct Globals
{
	uint16_t UsagePage;
	uint8_t	 ReportID;
	uint8_t	 Size;
	uint32_t Count;
	int32_t	 LogicalMin;
	uint32_t LogicalMaxRaw;
	uint8_t	 LogicalMaxBytes;
};

struct Locals
{
	uint32_t Usages[BT_HID_FIELD_USAGES];
	uint32_t Count;
	uint32_t Min;
	uint32_t Max;
	uint8_t	 HaveMin;
	uint8_t	 HaveMax;
};

struct Offset
{
	uint8_t	 ID;
	uint32_t Bits;
};

// --

// bt2 is built without the C library: no memset, which struct literals
// would call.
static void
Clear ( void * memory, uint32_t size )
{
	volatile uint8_t * data = memory;

	while ( size-- )
	{
		*data++ = 0;
	}
}

// --

static uint32_t
Unsigned ( const uint8_t * data, uint32_t size )
{
	uint32_t value = 0;
	uint32_t byte;

	for ( byte = 0; byte < size; byte++ )
	{
		value |= (uint32_t)data[byte] << ( 8 * byte );
	}

	return ( value );
}

// --

static int32_t
Signed ( uint32_t value, uint32_t size )
{
	if ( ( size == 1 ) && ( value & 0x80 ) )
	{
		return ( (int32_t)value - 0x100 );
	}

	if ( ( size == 2 ) && ( value & 0x8000 ) )
	{
		return ( (int32_t)value - 0x10000 );
	}

	return ( (int32_t)value );
}

// --

// A usage item of 4 bytes carries its own page; a shorter one uses the
// current Usage Page (HID 1.11, 6.2.2.8).
static uint32_t
FullUsage ( uint32_t value, uint32_t size, uint16_t page )
{
	return ( size == 4 ? value : ( (uint32_t)page << 16 ) | ( value & 0xffff ) );
}

// --

// Where the next input field of this report starts, in bits.
static struct Offset *
FindOffset ( struct Offset * offsets, uint32_t * count, uint8_t id )
{
	uint32_t index;

	for ( index = 0; index < *count; index++ )
	{
		if ( offsets[index].ID == id )
		{
			return ( &offsets[index] );
		}
	}

	if ( *count == REPORTS_MAX )
	{
		return ( NULL );
	}

	offsets[*count].ID	 = id;
	offsets[*count].Bits = 0;

	return ( &offsets[( *count )++] );
}

// --

int
BT2_ParseReportMap ( struct BTHIDReportMap * map, const uint8_t * descriptor, uint32_t length )
{
	struct Globals	   globals;
	struct Globals	   stack[STACK_DEPTH];
	struct Locals	   locals;
	struct Offset	   offsets[REPORTS_MAX];
	struct Offset *	   offset;
	struct BTHIDField *field;

	uint32_t position;
	uint32_t depth;
	uint32_t reports;
	uint32_t size;
	uint32_t value;
	uint32_t index;
	uint8_t	 prefix;
	uint8_t	 type;
	uint8_t	 tag;

	Clear ( map, sizeof ( *map ) );
	Clear ( &globals, sizeof ( globals ) );
	Clear ( &locals, sizeof ( locals ) );
	depth	= 0;
	reports = 0;

	for ( position = 0; position < length; position += 1 + size )
	{
		prefix = descriptor[position];

		if ( prefix == 0xfe )
		{
			// Long item: data size, long tag, data. None are defined.
			if ( position + 2 >= length )
			{
				return ( 0 );
			}

			size = 2 + descriptor[position + 1];

			if ( position + 1 + size > length )
			{
				return ( 0 );
			}

			continue;
		}

		size = prefix & 3;
		size = size == 3 ? 4 : size;
		type = ( prefix >> 2 ) & 3;
		tag	 = prefix >> 4;

		if ( position + 1 + size > length )
		{
			return ( 0 );
		}

		value = Unsigned ( &descriptor[position + 1], size );

		if ( type == 0 )	// main
		{
			if ( tag == MAIN_INPUT )
			{
				offset = FindOffset ( offsets, &reports, globals.ReportID );

				if ( ! offset )
				{
					return ( 0 );
				}

				if ( ( ! ( value & INPUT_CONSTANT ) ) && ( globals.Size ) && ( globals.Size <= 32 ) && ( globals.Count )
					 && ( globals.Count <= 255 ) )
				{
					if ( map->Count == BT_HID_FIELDS_MAX )
					{
						map->Truncated = 1;
					}
					else
					{
						field			  = &map->Fields[map->Count++];
						field->ReportID	  = globals.ReportID;
						field->Size		  = globals.Size;
						field->Count	  = (uint8_t)globals.Count;
						field->Offset	  = (uint16_t)offset->Bits;
						field->UsagePage  = globals.UsagePage;
						field->LogicalMin = globals.LogicalMin;
						// A maximum written as a negative number counts as one
						// only when the minimum is negative too.
						field->LogicalMax = globals.LogicalMin < 0
							? Signed ( globals.LogicalMaxRaw, globals.LogicalMaxBytes )
							: (int32_t)globals.LogicalMaxRaw;
						field->Flags = ( value & INPUT_VARIABLE ? BT_HID_FIELD_VARIABLE : 0 )
									 | ( value & INPUT_RELATIVE ? BT_HID_FIELD_RELATIVE : 0 )
									 | ( globals.LogicalMin < 0 ? BT_HID_FIELD_SIGNED : 0 );
						field->UsageCount = (uint8_t)locals.Count;

						for ( index = 0; index < locals.Count; index++ )
						{
							field->Usages[index] = locals.Usages[index];
						}

						field->UsageMin = locals.HaveMin ? locals.Min : 0;
						field->UsageMax = locals.HaveMax ? locals.Max : field->UsageMin;
					}
				}

				offset->Bits += globals.Size * globals.Count;
			}

			if ( ( tag == MAIN_INPUT ) || ( tag == MAIN_OUTPUT ) || ( tag == MAIN_FEATURE ) || ( tag == MAIN_COLLECTION )
				 || ( tag == MAIN_END_COLLECTION ) )
			{
				Clear ( &locals, sizeof ( locals ) );
			}
		}
		else if ( type == 1 )	// global
		{
			switch ( tag )
			{
				case GLOBAL_USAGE_PAGE:
					globals.UsagePage = (uint16_t)value;
					break;

				case GLOBAL_LOGICAL_MIN:
					globals.LogicalMin = Signed ( value, size );
					break;

				case GLOBAL_LOGICAL_MAX:
					globals.LogicalMaxRaw	= value;
					globals.LogicalMaxBytes = (uint8_t)size;
					break;

				case GLOBAL_REPORT_SIZE:
					globals.Size = (uint8_t)( value > 255 ? 255 : value );
					break;

				case GLOBAL_REPORT_ID:
					if ( ! value )
					{
						return ( 0 );	// report ID 0 is reserved
					}

					globals.ReportID = (uint8_t)value;
					map->UsesIDs	 = 1;
					break;

				case GLOBAL_REPORT_COUNT:
					globals.Count = value;
					break;

				case GLOBAL_PUSH:
					if ( depth == STACK_DEPTH )
					{
						return ( 0 );
					}

					stack[depth++] = globals;
					break;

				case GLOBAL_POP:
					if ( ! depth )
					{
						return ( 0 );
					}

					globals = stack[--depth];
					break;
			}
		}
		else if ( type == 2 )	// local
		{
			switch ( tag )
			{
				case LOCAL_USAGE:
					if ( locals.Count < BT_HID_FIELD_USAGES )
					{
						locals.Usages[locals.Count++] = FullUsage ( value, size, globals.UsagePage );
					}

					break;

				case LOCAL_USAGE_MIN:
					locals.Min	   = FullUsage ( value, size, globals.UsagePage );
					locals.HaveMin = 1;
					break;

				case LOCAL_USAGE_MAX:
					locals.Max	   = FullUsage ( value, size, globals.UsagePage );
					locals.HaveMax = 1;
					break;
			}
		}
	}

	return ( 1 );
}

// --

// Bits are numbered from bit 0 of byte 0 upwards (HID 1.11, 5.8).
static int
Extract ( const uint8_t * data, uint32_t length, uint32_t bit, uint32_t size, int sign, int32_t * value )
{
	uint32_t result = 0;
	uint32_t index;

	if ( ( bit + size + 7 ) / 8 > length )
	{
		return ( 0 );
	}

	for ( index = 0; index < size; index++ )
	{
		if ( data[( bit + index ) / 8] & ( 1 << ( ( bit + index ) % 8 ) ) )
		{
			result |= (uint32_t)1 << index;
		}
	}

	if ( ( sign ) && ( size < 32 ) && ( result & ( (uint32_t)1 << ( size - 1 ) ) ) )
	{
		result |= ~( ( (uint32_t)1 << size ) - 1 );
	}

	*value = (int32_t)result;

	return ( 1 );
}

// --

// The usage of value number index of a variable field.
static uint32_t
VariableUsage ( const struct BTHIDField * field, uint32_t index )
{
	uint32_t usage;

	if ( field->UsageCount )
	{
		return ( field->Usages[index < field->UsageCount ? index : field->UsageCount - 1U] );
	}

	usage = field->UsageMin + index;

	return ( usage > field->UsageMax ? field->UsageMax : usage );
}

// --

// The usage an array field's value selects, or 0 for none.
static uint32_t
ArrayUsage ( const struct BTHIDField * field, int32_t value )
{
	uint32_t index;
	uint32_t usage;

	if ( ( value < field->LogicalMin ) || ( value > field->LogicalMax ) )
	{
		return ( 0 );
	}

	index = (uint32_t)( value - field->LogicalMin );

	if ( field->UsageCount )
	{
		return ( index < field->UsageCount ? field->Usages[index] : 0 );
	}

	usage = field->UsageMin + index;

	return ( usage > field->UsageMax ? 0 : usage );
}

// --

struct State
{
	uint8_t	 HaveKeyboard;
	uint8_t	 HavePointer;
	uint8_t	 HaveConsumer;
	uint8_t	 Modifiers;
	uint8_t	 Keys[6];
	uint32_t KeyCount;
	uint8_t	 Buttons;
	int32_t	 X;
	int32_t	 Y;
	int32_t	 Wheel;
	int32_t	 Pan;
	uint16_t Consumer[4];
	uint32_t ConsumerCount;
};

// --

static void
AddKey ( struct State * state, uint32_t usage )
{
	uint32_t index;

	for ( index = 0; index < state->KeyCount; index++ )
	{
		if ( state->Keys[index] == usage )
		{
			return;
		}
	}

	if ( state->KeyCount < 6 )
	{
		state->Keys[state->KeyCount++] = (uint8_t)usage;
	}
	else
	{
		// More keys than the boot layout holds: report a rollover, as a
		// boot keyboard does (usage 1, ErrorRollOver).
		for ( index = 0; index < 6; index++ )
		{
			state->Keys[index] = 1;
		}
	}
}

// --

// One control's value. Array fields only come here for usages that are
// pressed.
static void
Apply ( struct State * state, const struct BTHIDField * field, uint32_t usage, int32_t value )
{
	uint16_t page = (uint16_t)( usage >> 16 );
	uint16_t id	  = (uint16_t)usage;
	uint32_t index;

	switch ( page )
	{
		case PAGE_KEYBOARD:
			state->HaveKeyboard = 1;

			if ( ( id >= 0xe0 ) && ( id <= 0xe7 ) )
			{
				if ( value )
				{
					state->Modifiers |= 1 << ( id - 0xe0 );
				}
			}
			else if ( ( id ) && ( id <= 0xdd ) && ( value ) )
			{
				AddKey ( state, id );
			}

			break;

		case PAGE_BUTTON:
			state->HavePointer = 1;

			if ( ( id >= 1 ) && ( id <= 8 ) && ( value ) )
			{
				state->Buttons |= 1 << ( id - 1 );
			}

			break;

		case PAGE_DESKTOP:
			if ( ! ( field->Flags & BT_HID_FIELD_RELATIVE ) )
			{
				break;	// absolute positions (tablets) are not handled
			}

			if ( id == DESKTOP_X )
			{
				state->HavePointer = 1;
				state->X += value;
			}
			else if ( id == DESKTOP_Y )
			{
				state->HavePointer = 1;
				state->Y += value;
			}
			else if ( id == DESKTOP_WHEEL )
			{
				state->HavePointer = 1;
				state->Wheel += value;
			}

			break;

		case PAGE_CONSUMER:
			if ( id == CONSUMER_PAN )
			{
				if ( field->Flags & BT_HID_FIELD_RELATIVE )
				{
					state->HavePointer = 1;
					state->Pan += value;
				}

				break;
			}

			state->HaveConsumer = 1;

			if ( ( ! id ) || ( ! value ) )
			{
				break;
			}

			for ( index = 0; index < state->ConsumerCount; index++ )
			{
				if ( state->Consumer[index] == id )
				{
					return;
				}
			}

			if ( state->ConsumerCount < 4 )
			{
				state->Consumer[state->ConsumerCount++] = id;
			}

			break;
	}
}

// --

static int16_t
Clamp16 ( int32_t value )
{
	return ( (int16_t)( value > 32767 ? 32767 : value < -32768 ? -32768 : value ) );
}

// --

static void
Put16 ( uint8_t * data, int32_t value )
{
	uint16_t v = (uint16_t)Clamp16 ( value );

	data[0] = (uint8_t)v;
	data[1] = (uint8_t)( v >> 8 );
}

// --

uint32_t
BT2_TranslateReport ( const struct BTHIDReportMap * map, uint8_t id, const uint8_t * data, uint32_t length,
					  struct BTHIDReport out[3] )
{
	const struct BTHIDField *field;
	struct State			 state;

	uint32_t index;
	uint32_t count;
	uint32_t usage;
	int32_t	 value;

	Clear ( &state, sizeof ( state ) );

	for ( index = 0; index < map->Count; index++ )
	{
		field = &map->Fields[index];

		if ( field->ReportID != id )
		{
			continue;
		}

		for ( count = 0; count < field->Count; count++ )
		{
			if ( ! Extract ( data, length, field->Offset + count * field->Size, field->Size,
							 field->Flags & BT_HID_FIELD_SIGNED, &value ) )
			{
				break;	// a short report: the rest is missing
			}

			if ( field->Flags & BT_HID_FIELD_VARIABLE )
			{
				Apply ( &state, field, VariableUsage ( field, count ), value );
			}
			else
			{
				usage = ArrayUsage ( field, value );

				// An array that reports nothing pressed still says which
				// kind of control the report is about.
				if ( usage & 0xffff )
				{
					Apply ( &state, field, usage, 1 );
				}
				else
				{
					Apply ( &state, field, ( field->UsageCount ? field->Usages[0] : field->UsageMin ) & 0xffff0000, 0 );
				}
			}
		}
	}

	count = 0;

	if ( state.HaveKeyboard )
	{
		Clear ( &out[count], sizeof ( out[count] ) );
		out[count].ID	   = BT_HID_BOOT_KEYBOARD;
		out[count].Length  = 8;
		out[count].Data[0] = state.Modifiers;

		for ( index = 0; index < state.KeyCount; index++ )
		{
			out[count].Data[2 + index] = state.Keys[index];
		}

		count++;
	}

	if ( state.HavePointer )
	{
		Clear ( &out[count], sizeof ( out[count] ) );
		out[count].ID	   = BT_HID_POINTER;
		out[count].Length  = 9;
		out[count].Data[0] = state.Buttons;
		Put16 ( &out[count].Data[1], state.X );
		Put16 ( &out[count].Data[3], state.Y );
		Put16 ( &out[count].Data[5], state.Wheel );
		Put16 ( &out[count].Data[7], state.Pan );
		count++;
	}

	if ( state.HaveConsumer )
	{
		Clear ( &out[count], sizeof ( out[count] ) );
		out[count].ID	  = BT_HID_CONSUMER;
		out[count].Length = 8;

		for ( index = 0; index < state.ConsumerCount; index++ )
		{
			Put16 ( &out[count].Data[2 * index], state.Consumer[index] );
		}

		count++;
	}

	return ( count );
}

// --
