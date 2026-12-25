#ifndef INTERFACES_BLUETOOTH2LEHID_H
#define INTERFACES_BLUETOOTH2LEHID_H

#include <interfaces/bluetooth2.h>

// Low Energy keyboards and mice (HID over GATT). Its own interface, so the
// main interface keeps its version: GetInterface wants the exact version.
#define BLUETOOTH2_LEHID_INTERFACE "lehid"
#define BLUETOOTH2_LEHID_VERSION 1

struct Bluetooth2LEHIDIFace
{
	struct InterfaceData Data;
	ULONG APICALL (*Obtain)( struct Bluetooth2LEHIDIFace *Self );
	ULONG APICALL (*Release)( struct Bluetooth2LEHIDIFace *Self );
	void APICALL (*Expunge)( struct Bluetooth2LEHIDIFace *Self );
	struct Interface *APICALL (*Clone)( struct Bluetooth2LEHIDIFace *Self );
	// Runs until cancelled (Input.Monitor.Cancel) or disconnected.
	enum BTHCIResult APICALL (*ConnectController)( struct Bluetooth2LEHIDIFace *Self, uint32_t unit,
		struct BTLEHIDInput *input, struct BTHCIError *error );
	// For the controller's driver, when a probe carries LEHID.
	enum BTHCIResult APICALL (*Connect)( struct Bluetooth2LEHIDIFace *Self, const struct BTACLTransport *transport,
		struct BTLEHIDInput *input, struct BTHCIError *error );
	// Delete the saved Low Energy bond with a device (most significant byte first).
	enum BTHCIResult APICALL (*Forget)( struct Bluetooth2LEHIDIFace *Self, uint32_t unit, const uint8_t *peer );
};

#endif
