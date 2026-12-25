
/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

// --

#include <proto/dos.h>
#include <dos/var.h>

#include "bt2_prefs.h"
#include "bt2_lebond.h"

// --

// Saved as a binary global variable, ENV(ARC):Bluetooth2/le-<local>-<peer>,
// next to the Classic bonds (whose names start with the local address, so
// the Prefs peer list passes over these). Version 1 layout: version, LTK,
// Rand, EDIV (LE), key size, authenticated.

#define LE_BOND_VERSION 1
#define LE_BOND_SIZE	( 1 + 16 + 8 + 2 + 1 + 1 )

// --

static void
AppendHex ( char ** text, const uint8_t * address )
{
	static const char hex[] = "0123456789abcdef";

	U32 byte;

	for ( byte = 0; byte < 6; byte++ )
	{
		*( *text )++ = hex[address[byte] >> 4];
		*( *text )++ = hex[address[byte] & 0x0f];
	}
}

// --

static void
LEBondName ( char * name, const uint8_t * local, const uint8_t * peer )
{
	static const char prefix[] = BT_BOND_PREFIX "le-";

	U32 byte;

	for ( byte = 0; byte < sizeof ( prefix ) - 1; byte++ )
	{
		*name++ = prefix[byte];
	}

	AppendHex ( &name, local );

	*name++ = '-';

	AppendHex ( &name, peer );

	*name = 0;
}

// --

static struct DOSIFace *
OpenDOS ( struct Bluetooth2Base * base, struct Library ** library )
{
	struct DOSIFace * dos;

	*library = base->Exec->OpenLibrary ( "dos.library", 50 );

	if ( ! *library )
	{
		return ( NULL );
	}

	dos = (PTR)base->Exec->GetInterface ( *library, "main", 1, NULL );

	if ( ! dos )
	{
		base->Exec->CloseLibrary ( *library );
	}

	return ( dos );
}

// --

static void
CloseDOS ( struct Bluetooth2Base * base, struct Library * library, struct DOSIFace * dos )
{
	base->Exec->DropInterface ( (PTR)dos );

	base->Exec->CloseLibrary ( library );
}

// --

static void
Wipe ( volatile uint8_t * data, U32 length )
{
	U32 byte;

	for ( byte = 0; byte < length; byte++ )
	{
		data[byte] = 0;
	}
}

// --

enum BTHCIResult
BT2_LoadLEKeys ( struct Bluetooth2Base * base, const uint8_t * local, const uint8_t * peer, struct BTLEKeys * keys )
{
	struct DOSIFace * dos;
	struct Library *  library;
	enum BTHCIResult  result;

	char	name[BT_LE_BOND_NAME_SIZE];
	uint8_t saved[LE_BOND_SIZE + 1];
	S32		length;
	U32		byte;

	dos = OpenDOS ( base, &library );

	if ( ! dos )
	{
		return ( BT_HCI_BOND_IO_ERROR );
	}

	LEBondName ( name, local, peer );

	base->Exec->ObtainSemaphore ( &base->BondLock );

	length = dos->GetVar ( name, (STRPTR)saved, sizeof ( saved ), BT_BOND_FLAGS | GVF_DONT_NULL_TERM );

	if ( ( length == LE_BOND_SIZE ) && ( saved[0] == LE_BOND_VERSION ) )
	{
		Wipe ( (volatile uint8_t *)keys, sizeof ( *keys ) );

		for ( byte = 0; byte < 16; byte++ )
		{
			keys->LTK[byte] = saved[1 + byte];
		}

		for ( byte = 0; byte < 8; byte++ )
		{
			keys->Rand[byte] = saved[17 + byte];
		}

		keys->EDIV			= saved[25] | ( saved[26] << 8 );
		keys->KeySize		= saved[27];
		keys->Authenticated = saved[28];
		keys->HaveLTK		= 1;
		result				= BT_HCI_OK;
	}
	else if ( length >= 0 )
	{
		result = BT_HCI_BOND_IO_ERROR;
	}
	else
	{
		result = ( dos->IoErr () == ERROR_OBJECT_NOT_FOUND ) ? BT_HCI_NO_SAVED_KEY : BT_HCI_BOND_IO_ERROR;
	}

	base->Exec->ReleaseSemaphore ( &base->BondLock );

	Wipe ( saved, sizeof ( saved ) );

	CloseDOS ( base, library, dos );

	return ( result );
}

// --

enum BTHCIResult
BT2_SaveLEKeys ( struct Bluetooth2Base * base, const uint8_t * local, const uint8_t * peer, const struct BTLEKeys * keys )
{
	struct DOSIFace * dos;
	struct Library *  library;

	char	name[BT_LE_BOND_NAME_SIZE];
	uint8_t saved[LE_BOND_SIZE];
	S32		ok;
	U32		byte;

	dos = OpenDOS ( base, &library );

	if ( ! dos )
	{
		return ( BT_HCI_BOND_IO_ERROR );
	}

	saved[0] = LE_BOND_VERSION;

	for ( byte = 0; byte < 16; byte++ )
	{
		saved[1 + byte] = keys->LTK[byte];
	}

	for ( byte = 0; byte < 8; byte++ )
	{
		saved[17 + byte] = keys->Rand[byte];
	}

	saved[25] = keys->EDIV & 0xff;
	saved[26] = keys->EDIV >> 8;
	saved[27] = keys->KeySize;
	saved[28] = keys->Authenticated;

	LEBondName ( name, local, peer );

	base->Exec->ObtainSemaphore ( &base->BondLock );

	ok = dos->SetVar ( name, (STRPTR)saved, sizeof ( saved ), BT_BOND_FLAGS | GVF_SAVE_VAR );

	base->Exec->ReleaseSemaphore ( &base->BondLock );

	Wipe ( saved, sizeof ( saved ) );

	CloseDOS ( base, library, dos );

	return ( ok ? BT_HCI_OK : BT_HCI_BOND_IO_ERROR );
}

// --

enum BTHCIResult
BT2_ForgetLEKeys ( struct Bluetooth2Base * base, const uint8_t * local, const uint8_t * peer )
{
	struct DOSIFace * dos;
	struct Library *  library;
	enum BTHCIResult  result;

	char name[BT_LE_BOND_NAME_SIZE];

	dos = OpenDOS ( base, &library );

	if ( ! dos )
	{
		return ( BT_HCI_BOND_IO_ERROR );
	}

	LEBondName ( name, local, peer );

	base->Exec->ObtainSemaphore ( &base->BondLock );

	if ( dos->DeleteVar ( name, BT_BOND_FLAGS | GVF_SAVE_VAR ) )
	{
		result = BT_HCI_OK;
	}
	else
	{
		result = ( dos->IoErr () == ERROR_OBJECT_NOT_FOUND ) ? BT_HCI_NO_SAVED_KEY : BT_HCI_BOND_IO_ERROR;
	}

	base->Exec->ReleaseSemaphore ( &base->BondLock );

	CloseDOS ( base, library, dos );

	return ( result );
}

// --

// --

// ENV:Bluetooth2/le-conn, for testing a peripheral that drops the link:
// "min max latency timeout fragment": the first four in HCI units
// (decimal), as BT2_OpenLELink takes them, then the largest ACL fragment
// to send (bytes, at least 5). Unset, or a 0, keeps the default.
void
BT2_ReadLEConnParams ( struct Bluetooth2Base * base, uint16_t params[5] )
{
	struct DOSIFace * dos;
	struct Library *  library;

	char  text[64];
	S32	  length;
	int32	  value;
	S32	  used;
	S32	  at;
	U32	  field;

	for ( field = 0; field < 5; field++ )
	{
		params[field] = 0;
	}

	dos = OpenDOS ( base, &library );

	if ( ! dos )
	{
		return;
	}

	length = dos->GetVar ( "Bluetooth2/le-conn", text, sizeof ( text ), GVF_GLOBAL_ONLY );

	for ( field = 0, at = 0; ( length > 0 ) && ( field < 5 ) && ( at < length ); field++ )
	{
		used = dos->StrToLong ( text + at, &value );

		if ( used <= 0 )
		{
			break;
		}

		params[field] = ( ( value > 0 ) && ( value < 0x10000 ) ) ? (uint16_t)value : 0;
		at += used;
	}

	CloseDOS ( base, library, dos );
}
