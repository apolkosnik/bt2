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
};

#endif
