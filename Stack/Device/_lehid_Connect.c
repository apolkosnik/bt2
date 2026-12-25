
/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

// --

#include "bt2_device.h"
#include "bt2_lebond.h"
#include <interfaces/bluetooth2lehid.h>

// --

static S32
ValidLEHIDInput ( const struct BTLEHIDInput * input )
{
	if ( ! input )
	{
		return ( FALSE );
	}

	if ( ! input->Input.Start )
	{
		return ( TRUE );
	}

	return ( ( input->Input.Report ) && ( input->Input.Stop ) );
}

// --

enum BTHCIResult
_lehid_Connect ( struct Bluetooth2LEHIDIFace * self, const struct BTACLTransport * transport, struct BTLEHIDInput * input,
					  struct BTHCIError * error )
{
	if ( ( ! transport ) || ( ! error ) || ( ! ValidLEHIDInput ( input ) ) )
	{
		return ( BT_HCI_INVALID_ARGUMENT );
	}

	return ( BT2_RunLEInput ( (PTR)self->Data.LibBase, transport, input, error ) );
}

// --

enum BTHCIResult
_lehid_ConnectController ( struct Bluetooth2LEHIDIFace * self, U32 unit, struct BTLEHIDInput * input,
								struct BTHCIError * error )
{
	static const struct BTControllerProbe emptyProbe = { 0 };
	struct Bluetooth2Base *				  base;
	struct BTControllerLocation			  location;
	struct BTControllerProbe			  probe;

	if ( ( ! error ) || ( ! ValidLEHIDInput ( input ) ) )
	{
		return ( BT_HCI_INVALID_ARGUMENT );
	}

	base = (PTR)self->Data.LibBase;

	base->Exec->CopyMem ( &emptyProbe, &probe, sizeof ( probe ) );

	input->Input.Monitor.Count = 0;
	input->Bonded			   = 0;
	input->SMPReason		   = 0;
	input->Passkey			   = 0;
	input->PasskeyShown		   = 0;
	input->Reports			   = 0;
	input->Phase			   = "queued";
	probe.Error				   = error;
	probe.LEHID				   = input;

	__atomic_store_n ( &input->Input.Monitor.Cancel, 0, __ATOMIC_RELAXED );

	return ( BT2_RequestLEHID ( base, unit, &location, &probe ) );
}

// --

enum BTHCIResult
_lehid_Forget ( struct Bluetooth2LEHIDIFace * self, U32 unit, const uint8_t * peer )
{
	struct Bluetooth2Base * base;
	struct BTController *	controller;

	uint8_t local[6];
	S32		found;

	if ( ! peer )
	{
		return ( BT_HCI_INVALID_ARGUMENT );
	}

	base  = (PTR)self->Data.LibBase;
	found = FALSE;

	base->Exec->ObtainSemaphore ( &base->ControllerLock );

	for ( controller = base->Controllers; controller; controller = controller->Next )
	{
		if ( ( controller->Unit == unit ) && ( controller->Ready ) )
		{
			base->Exec->CopyMem ( controller->Address, local, sizeof ( local ) );

			found = TRUE;

			break;
		}
	}

	base->Exec->ReleaseSemaphore ( &base->ControllerLock );

	if ( ! found )
	{
		return ( BT_HCI_NO_CONTROLLER );
	}

	return ( BT2_ForgetLEKeys ( base, local, peer ) );
}

// --
