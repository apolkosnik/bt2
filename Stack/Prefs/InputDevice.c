
/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

// --

#include <devices/input.h>
#include <devices/inputevent.h>
#include <proto/exec.h>
#include "bt2_prefs.h"
#include "HIDEvents.h"
#include "bt2_lebond.h"
#include "bt2_lehid.h"

struct BTInputDevice
{
	struct BTHIDEvents		Events;
	struct Bluetooth2Base * Base;
	struct BTController *	Controller;
	struct MsgPort *		Port;
	struct IOStdReq *		Request;
	LONG					Error;
	uint8_t					PreviousCode[2];
	uint8_t					PreviousQual[2];
};

// --

static int32_t
SendInputEvent ( void * context, uint8_t kind, uint16_t code, uint16_t qualifier, int16_t x, int16_t y )
{
	struct BTInputDevice * input;
	struct InputEvent	   event;

	LONG status;

	input = context;

	event = (struct InputEvent){ 0 };

	event.ie_Class	   = kind;
	event.ie_Code	   = code;
	event.ie_Qualifier = qualifier;

	if ( kind == IECLASS_RAWKEY )
	{
		event.ie_Prev1DownCode = input->PreviousCode[0];
		event.ie_Prev1DownQual = input->PreviousQual[0];
		event.ie_Prev2DownCode = input->PreviousCode[1];
		event.ie_Prev2DownQual = input->PreviousQual[1];
	}
	else
	{
		event.ie_X = x;
		event.ie_Y = y;
	}

	input->Request->io_Command = IND_ADDEVENT;
	input->Request->io_Data	   = &event;
	input->Request->io_Length  = sizeof ( event );

	status = input->Base->Exec->DoIO ( (APTR)input->Request );

	if ( status )
	{
		input->Error = status;

		return ( FALSE );
	}

	if ( ( kind == IECLASS_RAWKEY ) && ( ! ( code & IECODE_UP_PREFIX ) ) && ( ( code < 0x60 ) || ( code > 0x67 ) ) )
	{
		input->PreviousCode[1] = input->PreviousCode[0];
		input->PreviousCode[0] = code;
		input->PreviousQual[1] = input->PreviousQual[0];
		input->PreviousQual[0] = qualifier;
	}

	return ( TRUE );
}

// --

static int32_t
StartInput ( void * context )
{
	struct BTInputDevice * input;

	input = context;

	// The USB worker owns the reply port and runs the callbacks.
	input->Port = input->Base->Exec->AllocSysObjectTags ( ASOT_PORT, TAG_END );

	if ( ! input->Port )
	{
		return ( FALSE );
	}

	input->Request = input->Base->Exec->AllocSysObjectTags ( ASOT_IOREQUEST, ASOIOR_Size, sizeof ( *input->Request ),
															 ASOIOR_ReplyPort, input->Port, TAG_END );

	if ( input->Request )
	{
		input->Error = input->Base->Exec->OpenDevice ( "input.device", 0, (APTR)input->Request, 0 );

		if ( ! input->Error )
		{
			input->Events.Context = input;
			input->Events.Emit	  = SendInputEvent;
			input->Events.NumLock = TRUE;

			if ( input->Controller )
			{
				BT2_PrefsInputState ( input->Controller, BT2_PREFS_CONNECTED );
			}

			return ( TRUE );
		}

		input->Base->Exec->FreeSysObject ( ASOT_IOREQUEST, input->Request );
	}

	input->Base->Exec->FreeSysObject ( ASOT_PORT, input->Port );

	return ( FALSE );
}

// --

static int32_t
HandleInput ( void * context, const struct BTHIDReport * report )
{
	struct BTInputDevice * input;

	input = context;

	return ( ApplyHIDReport ( &input->Events, report ) );
}

// --

static void
StopInput ( void * context )
{
	struct BTInputDevice * input;

	input = context;

	ApplyHIDReport ( &input->Events, NULL );

	input->Base->Exec->CloseDevice ( (APTR)input->Request );

	input->Base->Exec->FreeSysObject ( ASOT_IOREQUEST, input->Request );

	input->Base->Exec->FreeSysObject ( ASOT_PORT, input->Port );
}

// --
enum BTHCIResult
BT2_PrefsRunInput ( struct BTController * controller, const uint8_t * peer )
{
	static const struct BTInputDevice	  emptyInput = { 0 };
	static const struct BTHIDInput		  emptyHID	 = { 0 };
	static const struct BTControllerProbe emptyProbe = { 0 };
	struct BTInputDevice				  input;
	struct BTHIDInput					  hid;
	struct BTControllerLocation			  location;
	struct BTControllerProbe			  probe;
	struct BTHCIError					  error;
	enum BTHCIResult					  result;

	S32 log;

	controller->Base->Exec->CopyMem ( &emptyInput, &input, sizeof ( input ) );

	controller->Base->Exec->CopyMem ( &emptyHID, &hid, sizeof ( hid ) );

	controller->Base->Exec->CopyMem ( &emptyProbe, &probe, sizeof ( probe ) );

	input.Base		 = controller->Base;
	input.Controller = controller;
	hid.Context		 = &input;
	hid.Start		 = StartInput;
	hid.Report		 = HandleInput;
	hid.Stop		 = StopInput;
	probe.HID		 = &hid.Monitor;
	probe.Error		 = &error;
	error			 = (struct BTHCIError){ 0 };

	input.Base->Exec->CopyMem ( peer, hid.Monitor.Address, sizeof ( hid.Monitor.Address ) );

	result = BT2_RequestForController ( input.Base, controller->Unit, controller, &location, &probe );

	input.Base->Exec->ObtainSemaphore ( &input.Base->ControllerLock );

	log = ( controller->Port ) && ( result != controller->LastResult );

	input.Base->Exec->ReleaseSemaphore ( &input.Base->ControllerLock );

	if ( ( log ) && ( result != BT_HCI_OK ) && ( result != BT_RFCOMM_CANCELLED ) && ( result != BT_HID_DISCONNECTED )
		 && ( result != BT_HCI_CONTROLLER_BUSY ) )
	{
		input.Base->Exec->DebugPrintF (
			"Bluetooth HID: unit %lu %s failed, result %lu, transport %ld, HCI $%04lx status $%02lx, input %ld\n",
			controller->Unit, input.Events.Context ? "input" : "connect", (U32)result, error.TransportError, (U32)error.Opcode,
			(U32)error.Status, input.Error );
	}

	return ( result );
}

// --

// A Low Energy session: the bridge counts reports for the caller and
// passes them to its callbacks, or to input.device.

struct LEInput
{
	struct BTHIDInput	   Bridge;
	struct BTInputDevice   Device;
	struct BTLEHIDInput *  Request;
	const struct BTHIDInput *Target;
	struct Bluetooth2Base *Base;
	uint8_t				   Local[6];
};

// --

static int32_t
LEStart ( void * context )
{
	struct LEInput * le;

	le = context;

	return ( le->Target->Start ( le->Target->Context ) );
}

// --

static int32_t
LEReport ( void * context, const struct BTHIDReport * report )
{
	struct LEInput * le;

	le = context;

	le->Base->Exec->CopyMem ( report, &le->Request->Last, sizeof ( *report ) );

	le->Request->Reports++;

	return ( le->Target->Report ( le->Target->Context, report ) );
}

// --

static void
LEStop ( void * context )
{
	struct LEInput * le;

	le = context;

	le->Target->Stop ( le->Target->Context );
}

// --

static void
LESaveKeys ( void * context, const struct BTLEKeys * keys )
{
	struct LEInput * le;
	enum BTHCIResult result;

	le = context;

	le->Request->PasskeyShown = 0;
	le->Request->Bonded		  = 2;

	result = BT2_SaveLEKeys ( le->Base, le->Local, le->Request->Input.Monitor.Address, keys );

	if ( result != BT_HCI_OK )
	{
		le->Base->Exec->DebugPrintF ( "Bluetooth LE HID: bond not saved (%lu)\n", (U32)result );
	}
}

// --

static void
LEPasskey ( void * context, uint32_t passkey )
{
	struct LEInput * le;

	le = context;

	le->Request->Passkey	  = passkey;
	le->Request->PasskeyShown = 1;

	le->Base->Exec->DebugPrintF ( "Bluetooth LE HID: type %06lu on the keyboard, then Enter\n", passkey );
}

// --

enum BTHCIResult
BT2_RunLEInput ( struct Bluetooth2Base * base, const struct BTACLTransport * transport, struct BTLEHIDInput * input,
				 struct BTHCIError * error )
{
	static const struct LEInput		  emptyLE	  = { 0 };
	static const struct BTLEHIDTarget emptyTarget = { 0 };
	struct BTControllerInfo			  info;
	struct BTLEHIDTarget			  target;
	struct LEInput					  le;
	struct BTLEHIDSession *			  work;
	enum BTHCIResult				  result;

	U32 byte;
	S32 own;

	base->Exec->CopyMem ( &emptyLE, &le, sizeof ( le ) );

	base->Exec->CopyMem ( &emptyTarget, &target, sizeof ( target ) );

	input->Phase = "controller";

	result = BT_ReadControllerInfo ( &transport->HCI, &info, error );

	if ( result != BT_HCI_OK )
	{
		return ( result );
	}

	le.Base			  = base;
	le.Request		  = input;
	le.Device.Base	  = base;
	le.Bridge.Context = &le;
	le.Bridge.Start	  = LEStart;
	le.Bridge.Report  = LEReport;
	le.Bridge.Stop	  = LEStop;

	own		  = ! input->Input.Start;
	le.Target = &input->Input;

	if ( own )
	{
		// bt2's own: input.device (no Prefs controller state to update)
		input->Input.Context = &le.Device;
		input->Input.Start	 = StartInput;
		input->Input.Report	 = HandleInput;
		input->Input.Stop	 = StopInput;
	}

	base->Exec->CopyMem ( info.Address, le.Local, sizeof ( le.Local ) );

	base->Exec->CopyMem ( input->Input.Monitor.Address, target.Address, sizeof ( target.Address ) );

	target.AddressType = input->AddressType;
	target.Context	   = &le;
	target.SaveKeys	   = LESaveKeys;
	target.Passkey	   = LEPasskey;
	target.Cancel	   = &input->Input.Monitor.Cancel;

	BT2_ReadLEConnParams ( base, target.ConnParams );

	if ( target.ConnParams[0] | target.ConnParams[1] | target.ConnParams[2] | target.ConnParams[3] | target.ConnParams[4] )
	{
		base->Exec->DebugPrintF ( "Bluetooth LE HID: connection parameters %lu %lu %lu %lu, fragment %lu (0 = default)\n",
								  (U32)target.ConnParams[0], (U32)target.ConnParams[1], (U32)target.ConnParams[2],
								  (U32)target.ConnParams[3], (U32)target.ConnParams[4] );
	}

	if ( ! input->Forget )
	{
		input->Phase = "bond";

		result = BT2_LoadLEKeys ( base, le.Local, target.Address, &target.Keys );

		if ( result == BT_HCI_OK )
		{
			target.HaveKeys = 1;
			input->Bonded	= 1;
		}
		else if ( result != BT_HCI_NO_SAVED_KEY )
		{
			base->Exec->DebugPrintF ( "Bluetooth LE HID: saved bond unreadable (%lu), pairing again\n", (U32)result );
		}
	}

	work = base->Exec->AllocVecTags ( sizeof ( *work ), AVT_Type, MEMF_PRIVATE, AVT_ClearWithValue, 0, TAG_END );

	if ( work )
	{
		result = BT2_LEHIDSession ( transport, &target, &le.Bridge, work, error );

		base->Exec->FreeVec ( work );
	}
	else
	{
		result = BT_HCI_NO_MEMORY;
	}

	input->Phase		= target.Phase;
	input->SMPReason	= target.SMPReason;
	input->PasskeyShown = 0;

	if ( own )
	{
		input->Input.Context = NULL;
		input->Input.Start	 = NULL;
		input->Input.Report	 = NULL;
		input->Input.Stop	 = NULL;
	}

	for ( byte = 0; byte < sizeof ( target.Keys ); byte++ )
	{
		( (volatile uint8_t *)&target.Keys )[byte] = 0;
	}

	if ( ( result != BT_HCI_OK ) && ( result != BT_RFCOMM_CANCELLED ) && ( target.Phase ) )
	{
		base->Exec->DebugPrintF ( "Bluetooth LE HID: stopped during %s, result %lu, transport %ld, HCI $%04lx status $%02lx\n",
								  target.Phase, (U32)result, error->TransportError, (U32)error->Opcode, (U32)error->Status );
	}

	return ( result );
}

// --
