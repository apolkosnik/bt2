#ifndef BT2_L2CAP_H
#define BT2_L2CAP_H

#include "bt2_hci.h"

#define BT_L2CAP_MTU 672
#define BT_L2CAP_HEADER 4
#define BT_L2CAP_SIGNAL_CID 0x0001
#define BT_L2CAP_SIGNAL_HEADER 4
#define BT_L2CAP_SIGNAL_REJECT 0x01
#define BT_SDP_PSM 0x0001
#define BT_SDP_SERVER_CID 0x0070
#define BT_AVCTP_PSM 0x0017
#define BT_AVCTP_CID 0x0071

struct BTL2CAPLink
{
	const struct BTACLTransport *Transport;
	struct BTPairRequest Peer;
	uint16_t Handle;
	uint16_t PacketSize;
	uint16_t Credits;
	uint16_t CreditLimit;
	uint16_t PeerMTU;
	const uint32_t *Cancel;
	uint32_t ExtraReadTimeouts;
	int CreditReadFailed;
	uint16_t SDPRemoteCID;
	uint16_t SDPPeerMTU;
	uint8_t ServeSDP;
	uint8_t SignalID;
	// The peer's AVRCP control channel, accepted while ServeAVCTP is set.
	uint16_t AVCTPRemoteCID;
	uint16_t AVCTPPeerMTU;
	uint8_t ServeAVCTP;
	// Set by BT2_PollL2CAP while it reads: hooked PDUs return instead of waiting for more.
	uint8_t Polling;
	// Optional: returns BT_HCI_TRANSPORT_TIMEOUT at once when no ACL data waits.
	int32_t (*PollACLChunk)( void *context, const uint8_t **data, uint32_t *length );
	const uint8_t *PendingChunk;
	uint32_t PendingLength;
	// Optional: AVRCP pass-through buttons, by operation ID; returns 0 for a button it does not handle.
	void *KeyContext;
	int (*Key)( void *context, uint8_t operation, int pressed );
	// AVRCP absolute volume, with the sink as target: 1 our configuration accepted, 2 the peer's done.
	uint8_t AVCTPConfigured;
	uint8_t AVCTPLabel;
	uint8_t VolumeState;
	// Optional: the sink's volume, 0 to 127, as it reports it (KeyContext is the context).
	void (*Volume)( void *context, uint32_t volume );
	// Optional: a volume to send the sink, 0 to 127, or -1 for none; taken when sent.
	int32_t *PendingVolume;
};

#define BT_VOLUME_NONE 0
#define BT_VOLUME_ASKED 1
#define BT_VOLUME_REPORTED 2
#define BT_VOLUME_UNSUPPORTED 3

struct BTL2CAPPacket
{
	uint8_t Data[BT_L2CAP_MTU + BT_L2CAP_HEADER];
	uint32_t Length;
	uint16_t CID;
};

struct BTL2CAPReadWindow
{
	uint32_t (*Now)( void *context );
	void *Context;
	uint32_t Deadline;
	uint32_t AssemblyDeadline;
	uint32_t Timeouts;
	uint32_t TimeoutLimit;
	int Partial;
};

struct BTL2CAPSignal
{
	const uint8_t *Data;
	uint16_t Length;
	uint8_t Code;
	uint8_t ID;
};

static inline uint16_t
BT_ReadLE16( const uint8_t *data )
{
	return ( data[0] | ( (uint16_t) data[1] << 8 ) );
}

static inline int
BT2_LinkCancelled( const struct BTL2CAPLink *link )
{
	return ( ( link->Cancel ) && ( __atomic_load_n( link->Cancel, __ATOMIC_RELAXED ) ) );
}

enum BTHCIResult BT2_OpenDataLink( struct BTL2CAPLink *link, const struct BTACLTransport *transport,
	const uint8_t *address, struct BTHCIError *error );
enum BTHCIResult BT2_CloseDataLink( struct BTL2CAPLink *link, enum BTHCIResult previous, struct BTHCIError *error );
enum BTHCIResult BT2_ReadL2CAPWindow( struct BTL2CAPLink *link, struct BTL2CAPPacket *pdu,
	uint32_t *reads, struct BTL2CAPReadWindow *window, struct BTHCIError *error );
enum BTHCIResult BT2_ReadL2CAPWithTimeouts( struct BTL2CAPLink *link, struct BTL2CAPPacket *pdu,
	uint32_t *reads, uint32_t retryLimit, struct BTHCIError *error );
enum BTHCIResult BT2_ReadL2CAP( struct BTL2CAPLink *link, struct BTL2CAPPacket *pdu,
	uint32_t *reads, struct BTHCIError *error );
enum BTHCIResult BT2_WriteL2CAP( struct BTL2CAPLink *link, uint16_t cid, const uint8_t *data, uint32_t length,
	struct BTHCIError *error );
enum BTHCIResult BT2_WriteSignal( struct BTL2CAPLink *link, uint8_t code, uint8_t id,
	const uint8_t *data, uint8_t length, struct BTHCIError *error );
void BT2_AccountCompletedPackets( struct BTL2CAPLink *link, const uint8_t *event, uint32_t length );
enum BTHCIResult BT2_ServeSDP( struct BTL2CAPLink *link, const uint8_t *data, uint32_t length,
	struct BTHCIError *error );
int BT2_DecodeSignal( const uint8_t **cursor, uint32_t *remaining, struct BTL2CAPSignal *signal );
enum BTHCIResult BT2_ServeAVCTP( struct BTL2CAPLink *link, const uint8_t *data, uint32_t length,
	struct BTHCIError *error );
enum BTHCIResult BT2_PollL2CAP( struct BTL2CAPLink *link, struct BTHCIError *error );
enum BTHCIResult BT2_AVRCPWork( struct BTL2CAPLink *link, struct BTHCIError *error );
void BT2_ClearLinkServices( struct BTL2CAPLink *link );

enum BTHCIResult BT2_ConfigurePeer( struct BTL2CAPLink *link, const struct BTL2CAPSignal *signal,
	uint16_t remoteCID, struct BTHCIError *error );
enum BTHCIResult BT2_OpenChannel( struct BTL2CAPLink *link, uint16_t psm, uint16_t localCID,
	uint16_t *remoteCID, struct BTHCIError *error );
enum BTHCIResult BT2_OpenTimedChannel( struct BTL2CAPLink *link, uint16_t psm, uint16_t localCID,
	uint16_t *remoteCID, uint32_t (*now)(void *), void *context, struct BTHCIError *error );
enum BTHCIResult BT2_ServiceSignal( struct BTL2CAPLink *link, const struct BTL2CAPSignal *signal,
	struct BTHCIError *error );

enum BTHCIResult BT2_OpenDataLinkWithPackets( struct BTL2CAPLink *link, const struct BTACLTransport *transport,
	const uint8_t *address, const uint8_t *key, uint16_t packetTypes, struct BTHCIError *error );
enum BTHCIResult BT2_OpenDataLinkWithKey( struct BTL2CAPLink *link, const struct BTACLTransport *transport,
	const uint8_t *address, const uint8_t *key, struct BTHCIError *error );
enum BTHCIResult BT2_TestRFCOMMWithKey( const struct BTACLTransport *transport, struct BTRFCOMMTest *test,
	const uint8_t *key, struct BTHCIError *error );

enum BTHCIResult BT2_ExchangeRFCOMMWithKey( const struct BTACLTransport *transport, struct BTRFCOMMTransfer *transfer,
	const uint8_t *key, struct BTHCIError *error );

#endif
