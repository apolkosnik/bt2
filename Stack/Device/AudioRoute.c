
/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

// --

#include "bt2_device.h"
#include "bt2_a2dp.h"
#include "bt2_prefs.h"
#include "bt2_share.h"
#include <interfaces/bluetooth2audio.h>

// --

S32
BT2_AudioRouteAddController ( struct Bluetooth2AudioIFace * self, struct MsgPort * port,
	const struct BTControllerLocation * location )
{
	return ( RegisterController ( (PTR)self->Data.LibBase, port, location,
		LECapabilities ( TRUE ) | BT2_CAP_A2DP | BT2_CAP_PCM | BT2_CAP_HID | BT2_CAP_HID_INPUT |
		BT2_CAP_SHARE | BT2_CAP_PCM_ROUTE ) );
}

// --

enum BTHCIResult
BT2_AudioRoutePlayController ( struct Bluetooth2AudioIFace * self, const uint8_t * local,
	struct BTAudioRoute * route, struct BTHCIError * error )
{
	struct Bluetooth2Base * base;
	struct BTController * controller;
	struct BTControllerLocation location;
	struct BTControllerProbe probe;
	enum BTHCIResult result;

	if ( ( ! local ) || ( ! route ) || ( ! route->Sent ) || ( ! ValidPCM ( &route->PCM ) ) )
	{
		return ( BT_HCI_INVALID_ARGUMENT );
	}

	base = (PTR)self->Data.LibBase;

	base->Exec->ObtainSemaphore ( &base->ControllerLock );

	controller = BT2_PrefsFindAdapter ( base, local );

	if ( controller )
	{
		controller->References++;
	}

	base->Exec->ReleaseSemaphore ( &base->ControllerLock );

	if ( ! controller )
	{
		return ( BT_HCI_NO_CONTROLLER );
	}

	probe.Info			= NULL;
	probe.Error			= error;
	probe.Inquiry		= NULL;
	probe.Pair			= NULL;
	probe.Bond			= NULL;
	probe.RemoteName	= NULL;
	probe.Visibility	= NULL;
	probe.EchoAddress	= NULL;
	probe.Services		= NULL;
	probe.RFCOMM		= NULL;
	probe.Serial		= NULL;
	probe.SerialFile	= NULL;
	probe.SerialCapture = NULL;
	probe.ObjectPush	= NULL;
	probe.LE			= NULL;
	probe.Audio			= NULL;
	probe.PCM			= &route->PCM;
	probe.HID			= NULL;

	probe.Share = NULL;
	probe.AudioRoute = route;
	route->PCM.Audio.FileError = 0;
	route->PCM.Audio.FramesSent = 0;
	route->PCM.Audio.Signal = 0;
	route->PCM.Audio.Status = 0;

	result = BT2_RequestPCMRoute ( base, controller, &location, &probe );

	BT2_ReleaseController ( base, controller );

	return ( result );
}

// --

enum BTHCIResult
BT2_AudioRoutePlayPolled ( struct Bluetooth2AudioIFace * self, const struct BTACLTransport * transport,
	int32_t ( *poll ) ( void * context, const uint8_t ** data, uint32_t * length ),
	struct BTAudioRoute * route, struct BTHCIError * error )
{
	struct BTAudioSource source;

	if ( ( ! route ) || ( ! route->Sent ) || ( ! ValidPCM ( &route->PCM ) ) )
	{
		return ( BT_HCI_INVALID_ARGUMENT );
	}

	source.Skip = NULL;
	source.BytesLeft = 0;
	source.Ended = FALSE;
	source.File = route->PCM.Context;
	source.Read = route->PCM.Read;
	source.Request = &route->PCM.Audio;
	source.Channels = 2;
	source.Live = TRUE;
	source.RequireBond = TRUE;
	source.Poll = poll;
	source.Sent = route->Sent;

	return ( PlayAudioSource ( (PTR)self->Data.LibBase, transport, &source, error ) );
}

// --

enum BTHCIResult
BT2_AudioRoutePlay ( struct Bluetooth2AudioIFace * self, const struct BTACLTransport * transport,
	struct BTAudioRoute * route, struct BTHCIError * error )
{
	return ( BT2_AudioRoutePlayPolled ( self, transport, NULL, route, error ) );
}

// --
