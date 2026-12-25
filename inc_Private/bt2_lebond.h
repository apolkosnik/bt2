#ifndef BT2_LEBOND_H
#define BT2_LEBOND_H

#include "bt2_all.h"
#include "bt2_smp.h"

// "Bluetooth2/le-" + 12 + "-" + 12 + NUL
#define BT_LE_BOND_NAME_SIZE ( sizeof( "Bluetooth2/le-" ) + 25 )

enum BTHCIResult BT2_LoadLEKeys( struct Bluetooth2Base *base, const uint8_t *local, const uint8_t *peer,
	struct BTLEKeys *keys );
enum BTHCIResult BT2_SaveLEKeys( struct Bluetooth2Base *base, const uint8_t *local, const uint8_t *peer,
	const struct BTLEKeys *keys );
void BT2_ReadLEConnParams( struct Bluetooth2Base *base, uint16_t params[5] );
enum BTHCIResult BT2_ForgetLEKeys( struct Bluetooth2Base *base, const uint8_t *local, const uint8_t *peer );

// InputDevice.c: a Low Energy HID session, fed to input.device unless the
// caller gave its own callbacks.
enum BTHCIResult BT2_RunLEInput( struct Bluetooth2Base *base, const struct BTACLTransport *transport,
	struct BTLEHIDInput *input, struct BTHCIError *error );

#endif
