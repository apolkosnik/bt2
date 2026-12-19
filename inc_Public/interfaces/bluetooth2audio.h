#ifndef INTERFACES_BLUETOOTH2AUDIO_H
#define INTERFACES_BLUETOOTH2AUDIO_H

#include <exec/interfaces.h>
#include "Bluetooth.h"

#define BLUETOOTH2_AUDIO_INTERFACE "audio-route"
#define BLUETOOTH2_AUDIO_VERSION 1

// Version 2 is also there, with PlayPolled added at the end. Like Play, for
// a transport that can also read ACL data without waiting: poll returns
// BT_HCI_TRANSPORT_TIMEOUT at once when none has arrived. bt2 then answers
// the sink while it streams, so the headphones' AVRCP buttons work. Each
// chunk stays valid until the next transport call, as with ReadACLChunk.
// Version 1 has no PlayPolled: call it only through version 2.
//
// Version 2 also has SetButtonHandler. bt2 turns the sink's play, pause,
// stop, forward and backward buttons into media keys itself; any other
// AVRCP pass-through button (such as volume up 0x41, volume down 0x42 and
// mute 0x43) goes to this handler, on the controller task, as the
// operation ID and 1 for pressed or 0 for released. The handler returns
// nonzero when it used the button. One handler for the device: a new one
// replaces the old, and NULL removes it. Once SetButtonHandler returns, the
// old handler is not running and is not called again.
//
// Version 2 also does AVRCP 1.4 absolute volume, where the sink keeps the
// volume and applies it. While a stream runs, bt2 asks the sink to report
// its volume; SetVolumeHandler's handler gets each report, 0 to 127, on the
// controller task (same rules as SetButtonHandler). SetSinkVolume asks the
// sink to change its volume, 0 to 127: the stream that runs, or the next,
// sends the latest value once the sink reports. Sinks without absolute
// volume never call the handler.
#define BLUETOOTH2_AUDIO_POLLED_VERSION 2

struct BTAudioRoute
{
	struct BTAudioPCM PCM;
	// Called on the controller task after successfully submitting a media packet.
	void (*Sent)( void *context, uint32_t frames );
};

struct Bluetooth2AudioIFace
{
	struct InterfaceData Data;
	ULONG APICALL (*Obtain)( struct Bluetooth2AudioIFace *Self );
	ULONG APICALL (*Release)( struct Bluetooth2AudioIFace *Self );
	void APICALL (*Expunge)( struct Bluetooth2AudioIFace *Self );
	struct Interface *APICALL (*Clone)( struct Bluetooth2AudioIFace *Self );
	int32_t APICALL (*AddController)( struct Bluetooth2AudioIFace *Self, struct MsgPort *port,
		const struct BTControllerLocation *location );
	enum BTHCIResult APICALL (*PlayController)( struct Bluetooth2AudioIFace *Self, const uint8_t *local,
		struct BTAudioRoute *route, struct BTHCIError *error );
	enum BTHCIResult APICALL (*Play)( struct Bluetooth2AudioIFace *Self, const struct BTACLTransport *transport,
		struct BTAudioRoute *route, struct BTHCIError *error );
	enum BTHCIResult APICALL (*PlayPolled)( struct Bluetooth2AudioIFace *Self, const struct BTACLTransport *transport,
		int32_t (*poll)( void *context, const uint8_t **data, uint32_t *length ),
		struct BTAudioRoute *route, struct BTHCIError *error );
	void APICALL (*SetButtonHandler)( struct Bluetooth2AudioIFace *Self,
		int32_t (*handler)( void *context, uint8_t operation, int32_t pressed ), void *context );
	void APICALL (*SetVolumeHandler)( struct Bluetooth2AudioIFace *Self,
		void (*handler)( void *context, uint32_t volume ), void *context );
	void APICALL (*SetSinkVolume)( struct Bluetooth2AudioIFace *Self, uint32_t volume );
};

#endif
