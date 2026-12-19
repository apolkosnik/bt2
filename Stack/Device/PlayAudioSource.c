
/*
**          -+- Bluetooth -+-
** Copyright (c) 2026 by Rene W. Olsen
**
** SPDX-License-Identifier: GPL-3.0-or-later
*/

// --

#include <proto/timer.h>
#include <devices/input.h>
#include <devices/inputevent.h>
#include <libraries/keymap.h>
#include "bt2_device.h"
#include "bt2_a2dp.h"

// --

struct BTAudioClock
{
	struct Bluetooth2Base * Base;
	struct BTDeadline		Timer;
	struct TimeVal			Start;
	struct TimeVal			LastWrite;
	U32						Next;
	U32						PeakLag;
	U32						LatePackets;
	U32						Started;
};

// The sink's AVRCP buttons, as the media keys of a multimedia keyboard.
struct BTAudioKeys
{
	struct Bluetooth2Base * Base;
	struct MsgPort *		Port;
	struct IOStdReq *		Request;
	S32						Opened;
};

// --

#define AVRCP_VOLUME_UP	   0x41
#define AVRCP_VOLUME_DOWN  0x42
#define AVRCP_MUTE		   0x43
#define AVRCP_PLAY		   0x44
#define AVRCP_STOP		   0x45
#define AVRCP_PAUSE		   0x46
#define AVRCP_FORWARD	   0x4b
#define AVRCP_BACKWARD	   0x4c

// --

#define BT_AUDIO_PREROLL_US 40000U
#define BT_AUDIO_LAG_US		25000U
#define BT_AUDIO_RESYNC_US	120000U

// --

static uint32_t
AudioTime ( PTR context )
{
	struct BTAudioClock * clock;
	struct TimeVal now;

	clock = context;

	clock->Timer.Interface->GetUpTime ( &now );

	return ( now.Seconds * 1000000U + now.Microseconds );
}

// --

static int
PaceAudio ( PTR context, uint32_t microseconds )
{
	struct BTAudioClock * clock;
	struct TimeVal		  now;

	U32 current;
	U32 wait;
	U32 lag;
	S32 result;

	clock = context;

	clock->Timer.Interface->GetUpTime ( &now );

	current = now.Seconds * 1000000U + now.Microseconds;

	if ( ! microseconds )
	{
		clock->Next		 = current - BT_AUDIO_PREROLL_US;
		clock->Start	 = now;
		clock->LastWrite = now;
		clock->Started	 = TRUE;

		return ( BT_AUDIO_ON_TIME );
	}

	if ( microseconds != BT_A2DP_DRAIN_US )
	{
		clock->LastWrite = now;
	}

	clock->Next += microseconds;
	wait = clock->Next - current;

	if ( wait > 0x80000000U )
	{
		lag = current - clock->Next;

		if ( lag <= BT_AUDIO_PREROLL_US + BT_AUDIO_LAG_US )
		{
			return ( BT_AUDIO_ON_TIME );
		}

		lag -= BT_AUDIO_PREROLL_US;
		clock->LatePackets++;

		if ( lag > clock->PeakLag )
		{
			clock->PeakLag = lag;
		}

		if ( lag > BT_AUDIO_RESYNC_US )
		{
			// Avoid sending a long burst after a stalled link starts moving again.
			clock->Next = current - BT_AUDIO_PREROLL_US;
		}

		return ( BT_AUDIO_LATE );
	}

	if ( ! wait )
	{
		return ( BT_AUDIO_ON_TIME );
	}

	clock->Timer.Request->Request.io_Command = TR_ADDREQUEST;
	clock->Timer.Request->Time.Seconds		 = wait / 1000000U;
	clock->Timer.Request->Time.Microseconds	 = wait % 1000000U;

	result = clock->Base->Exec->DoIO ( (PTR)clock->Timer.Request );

	return ( result ? BT_AUDIO_CLOCK_ERROR : BT_AUDIO_ON_TIME );
}

// --

static int
AudioKey ( PTR context, uint8_t operation, int pressed )
{
	struct BTAudioKeys * keys;
	struct InputEvent	 event;
	UWORD				 code;

	keys = context;

	switch ( operation )
	{
		case AVRCP_PLAY:
		case AVRCP_PAUSE:
		{
			code = RAWKEY_MEDIA_PLAY_PAUSE;
			break;
		}

		case AVRCP_STOP:
		{
			code = RAWKEY_MEDIA_STOP;
			break;
		}

		case AVRCP_FORWARD:
		{
			code = RAWKEY_MEDIA_NEXT_TRACK;
			break;
		}

		case AVRCP_BACKWARD:
		{
			code = RAWKEY_MEDIA_PREV_TRACK;
			break;
		}

		default:
		{
			// Volume and the rest: the audio-route client's, if it takes them.
			int32_t used;

			keys->Base->Exec->ObtainSemaphore ( &keys->Base->ButtonLock );

			used = keys->Base->ButtonHandler
				? keys->Base->ButtonHandler ( keys->Base->ButtonContext, operation, pressed ) : FALSE;

			keys->Base->Exec->ReleaseSemaphore ( &keys->Base->ButtonLock );

			keys->Base->Exec->DebugPrintF ( "Bluetooth2 AVRCP: button $%02lx %s, %s.\n", (U32)operation,
				pressed ? "pressed" : "released", used ? "passed to the audio client" : "not handled" );

			return ( used ? TRUE : FALSE );
		}
	}

	// Opened on the first button, on the controller task that runs the stream.
	if ( ! keys->Opened )
	{
		keys->Opened = -1;
		keys->Port	 = keys->Base->Exec->AllocSysObjectTags ( ASOT_PORT, TAG_END );

		if ( keys->Port )
		{
			keys->Request = keys->Base->Exec->AllocSysObjectTags ( ASOT_IOREQUEST, ASOIOR_Size, sizeof ( *keys->Request ),
																   ASOIOR_ReplyPort, keys->Port, TAG_END );
		}

		if ( ( keys->Request ) && ( ! keys->Base->Exec->OpenDevice ( "input.device", 0, (PTR)keys->Request, 0 ) ) )
		{
			keys->Opened = 1;
		}
	}

	if ( keys->Opened < 0 )
	{
		return ( FALSE );
	}

	event = (struct InputEvent){ 0 };
	event.ie_Class = IECLASS_RAWKEY;
	event.ie_Code  = code | ( pressed ? 0 : IECODE_UP_PREFIX );

	keys->Request->io_Command = IND_ADDEVENT;
	keys->Request->io_Data	  = &event;
	keys->Request->io_Length  = sizeof ( event );

	keys->Base->Exec->DoIO ( (PTR)keys->Request );

	keys->Base->Exec->DebugPrintF ( "Bluetooth2 AVRCP: button $%02lx %s, key $%02lx.\n", (U32)operation,
		pressed ? "pressed" : "released", (U32)code );

	return ( TRUE );
}

// --

static void
AudioVolume ( PTR context, uint32_t volume )
{
	struct BTAudioKeys * keys;

	keys = context;

	keys->Base->Exec->ObtainSemaphore ( &keys->Base->ButtonLock );

	if ( keys->Base->VolumeHandler )
	{
		keys->Base->VolumeHandler ( keys->Base->VolumeContext, volume );
	}

	keys->Base->Exec->ReleaseSemaphore ( &keys->Base->ButtonLock );
}

// --

static void
CloseAudioKeys ( struct BTAudioKeys * keys )
{
	if ( keys->Opened > 0 )
	{
		keys->Base->Exec->CloseDevice ( (PTR)keys->Request );
	}

	if ( keys->Request )
	{
		keys->Base->Exec->FreeSysObject ( ASOT_IOREQUEST, keys->Request );
	}

	if ( keys->Port )
	{
		keys->Base->Exec->FreeSysObject ( ASOT_PORT, keys->Port );
	}
}

// --

enum BTHCIResult
PlayAudioSource ( struct Bluetooth2Base * base, const struct BTACLTransport * transport, struct BTAudioSource * source,
				  struct BTHCIError * error )
{
	struct BTAudioClock		 clock;
	struct BTAudioKeys		 keys;
	struct BTAudioPlayback * audio;
	enum BTHCIResult		 result;

	uint8_t key[BT_LINK_KEY_SIZE];
	U32		byte;

	audio = source->Request;

	if ( __atomic_load_n ( &audio->Cancel, __ATOMIC_RELAXED ) )
	{
		return ( BT_RFCOMM_CANCELLED );
	}

	clock.Base		  = base;
	clock.Started	  = FALSE;
	clock.PeakLag	  = 0;
	clock.LatePackets = 0;
	source->Clock	  = &clock;
	source->Pace	  = PaceAudio;
	source->Now	  = AudioTime;

	keys.Base	  = base;
	keys.Port	  = NULL;
	keys.Request  = NULL;
	keys.Opened	  = 0;
	source->Keys  = &keys;
	source->Key	  = AudioKey;
	source->Volume = AudioVolume;
	source->PendingVolume = &base->PendingVolume;

	result = OpenDeadline ( base, &clock.Timer, 0 );

	if ( result != BT_HCI_OK )
	{
		return ( result );
	}

	source->Stage = "saved bond lookup";
	source->CreditReadFailed = 0;

	result = BT2_LoadBondKey ( base, &transport->HCI, audio->Address, key, error );

	if ( ( result == BT_HCI_OK ) || ( ( result == BT_HCI_NO_SAVED_KEY ) && ( ! source->RequireBond ) ) )
	{
		result = BT2_PlayA2DP ( transport, source, result == BT_HCI_OK ? key : NULL, error );
	}

	if ( ( result != BT_HCI_OK ) && ( result != BT_RFCOMM_CANCELLED ) &&
		( ! __atomic_load_n ( &audio->Cancel, __ATOMIC_RELAXED ) ) )
	{
		base->Exec->DebugPrintF ( "Bluetooth2 A2DP: %s failed, result %lu, HCI opcode $%04lx, protocol status $%02lx, transport %ld.\n",
			source->Stage, (U32)result, (U32)error->Opcode, (U32)error->Status, (S32)error->TransportError );

		if ( result == BT_ACL_READ_ERROR )
		{
			base->Exec->DebugPrintF ( "Bluetooth2 A2DP: failure while %s.\n",
				source->CreditReadFailed ? "waiting for controller ACL credits" : "receiving ACL data" );
		}
	}

	for ( byte = 0; byte < sizeof ( key ); byte++ )
	{
		( (volatile uint8_t *)key )[byte] = 0;
	}

	if ( ( clock.Started ) && ( audio->FramesSent ) )
	{
		U32 elapsed;
		U32 expected;

		elapsed	 = ( clock.LastWrite.Seconds - clock.Start.Seconds ) * 1000U + clock.LastWrite.Microseconds / 1000U
				   - clock.Start.Microseconds / 1000U;
		expected = ( audio->FramesSent / audio->Rate ) * 1000U + ( audio->FramesSent % audio->Rate ) * 1000U / audio->Rate;

		base->Exec->DebugPrintF (
			"Bluetooth2 A2DP: %lu Hz, %lu sample frames (%lu ms), sent in %lu ms, %lu late packets, peak lag %lu ms.\n",
			(U32)audio->Rate, (U32)audio->FramesSent, expected, elapsed, clock.LatePackets, clock.PeakLag / 1000U );
	}

	CloseDeadline ( base, &clock.Timer );
	CloseAudioKeys ( &keys );

	return ( result );
}

// --
