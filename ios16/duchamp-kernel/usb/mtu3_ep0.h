/* SPDX-License-Identifier: GPL-2.0-only
 * USB2 EP0 request planner for the POCO MTU3 device controller.
 * Transport-independent: the MAC adapter feeds the eight SETUP bytes and
 * completes ACK transactions only on a successful status stage. Descriptor
 * bytes belong to the USB function, not to the controller. One configuration,
 * interface zero, alternate zero for the initial enumeration path.
 */
#ifndef DUCHAMP_MTU3_EP0_H
#define DUCHAMP_MTU3_EP0_H
#include <stdint.h>

enum mtu3_ep0_kind { MTU3_EP0_STALL, MTU3_EP0_ACK, MTU3_EP0_IN };
struct mtu3_usb_descriptor {
	uint8_t type, index;
	uint16_t language;
	const uint8_t *bytes;
	uint16_t length;
};
struct mtu3_ep0_reply {
	enum mtu3_ep0_kind kind;
	const uint8_t *bytes;
	uint16_t length;
	uint8_t zlp;
	uint32_t generation;
};
struct mtu3_ep0 {
	uint32_t generation;
	uint8_t address, configuration, pending, value;
	uint8_t reply[2];
	/* the function's bulk endpoints (0: none); kept across a bus reset */
	uint8_t bulk_in, bulk_out;
	/* more endpoints of the configuration (0: unused), and how many interfaces it has (0 counts as 1) */
	uint8_t extra[6];
	uint8_t interfaces;
};
enum { MTU3_SET_ADDRESS = 1, MTU3_SET_CONFIG = 2, MTU3_CLEAR_HALT = 3 };

static inline int mtu3_ep0_bulk(const struct mtu3_ep0 *ep, uint16_t index)
{
	if (!ep->configuration || !index)
		return 0;
	if ((ep->bulk_in && index == ep->bulk_in) || (ep->bulk_out && index == ep->bulk_out))
		return 1;
	for (unsigned i = 0; i < sizeof(ep->extra); i++)
		if (ep->extra[i] && index == ep->extra[i])
			return 1;
	return 0;
}

static inline int mtu3_ep0_interface(const struct mtu3_ep0 *ep, uint16_t index)
{
	return ep->configuration && index < (ep->interfaces ? ep->interfaces : 1);
}

static inline void mtu3_ep0_reset(struct mtu3_ep0 *ep)
{
	/* Do not reuse a pre-reset completion token. */
	ep->generation++;
	ep->address = ep->configuration = ep->pending = ep->value = 0;
}
static inline void mtu3_ep0_status(struct mtu3_ep0 *ep, uint32_t generation, int ok)
{
	if (generation != ep->generation) return;
	if (ok) {
		if (ep->pending == MTU3_SET_ADDRESS) ep->address = ep->value;
		if (ep->pending == MTU3_SET_CONFIG) ep->configuration = ep->value;
	}
	ep->pending = 0;
}
static inline uint16_t mtu3_ep0_le16(const uint8_t *p)
{ return p[0] | (uint16_t)p[1] << 8; }

enum { MTU3_LOG_REQUEST = 0x53, MTU3_LOG_REPLY_SIZE = 1024, MTU3_LOG_HEADER_SIZE = 12 };

static inline int
mtu3_log_request(const struct mtu3_ep0 *ep, const uint8_t packet[8], int enabled,
    uint64_t end, uint32_t (*copy)(uint64_t *, char *, uint32_t),
    uint8_t reply[MTU3_LOG_REPLY_SIZE])
{
	if (!enabled || !ep->configuration || packet[0] != 0xc0 ||
	    packet[1] != MTU3_LOG_REQUEST || mtu3_ep0_le16(packet + 6) != MTU3_LOG_REPLY_SIZE)
		return 0;
	uint64_t position = mtu3_ep0_le16(packet + 2) | (uint32_t)mtu3_ep0_le16(packet + 4) << 16;
	if (position > end)
		return 0;
	__builtin_memset(reply, 0, MTU3_LOG_REPLY_SIZE);
	uint32_t length = copy(&position, (char *)reply + MTU3_LOG_HEADER_SIZE,
	    MTU3_LOG_REPLY_SIZE - MTU3_LOG_HEADER_SIZE);
	for (unsigned i = 0; i < 8; i++)
		reply[i] = (uint8_t)(position >> (8 * i));
	for (unsigned i = 0; i < 4; i++)
		reply[8 + i] = (uint8_t)(length >> (8 * i));
	return 1;
}

static inline struct mtu3_ep0_reply
mtu3_ep0_setup(struct mtu3_ep0 *ep, const struct mtu3_usb_descriptor *d, unsigned count,
    const uint8_t *packet, unsigned size)
{
	struct mtu3_ep0_reply r = {.generation = ++ep->generation};
	ep->pending = 0; /* SETUP aborts the previous transfer */
	if (!packet || size != 8) return r;
	uint8_t bm = packet[0], req = packet[1];
	uint16_t value = mtu3_ep0_le16(packet + 2), index = mtu3_ep0_le16(packet + 4);
	uint16_t wanted = mtu3_ep0_le16(packet + 6);
	if (bm == 0x80 && req == 6 && wanted) {
		unsigned type = value >> 8, slot = value & 255;
		if (type != 3 && index) return r;
		for (unsigned i = 0; i < count; i++) {
			if (d[i].type != type || d[i].index != slot || d[i].language != index ||
			    !d[i].bytes || d[i].length < 2 || d[i].bytes[1] != type ||
			    d[i].bytes[0] < 2 || d[i].bytes[0] > d[i].length) continue;
			r.kind = MTU3_EP0_IN;
			r.bytes = d[i].bytes;
			r.length = wanted < d[i].length ? wanted : d[i].length;
			r.zlp = r.length < wanted && (r.length % 64 == 0);
			return r;
		}
		return r;
	}
	if (!bm && !index && !wanted) {
		if (req == 5 && value <= 127 && !ep->configuration) {
			ep->pending = MTU3_SET_ADDRESS;
		} else if (req == 9 && value <= 1 && ep->address) {
			ep->pending = MTU3_SET_CONFIG;
		} else return r;
		ep->value = (uint8_t)value;
		r.kind = MTU3_EP0_ACK;
		return r;
	}
	/* CLEAR_FEATURE(ENDPOINT_HALT) on a bulk endpoint: the MAC resets its toggle at the status stage */
	if (bm == 0x02 && req == 1 && !value && !wanted && mtu3_ep0_bulk(ep, index)) {
		ep->pending = MTU3_CLEAR_HALT;
		ep->value = (uint8_t)index;
		r.kind = MTU3_EP0_ACK;
		return r;
	}
	if (bm == 0x01 && req == 11 && !value && !wanted && mtu3_ep0_interface(ep, index)) {
		r.kind = MTU3_EP0_ACK;
		return r;
	}
	if (value) return r;
	ep->reply[0] = ep->reply[1] = 0;
	if (bm == 0x80 && req == 8 && !index && wanted == 1 && ep->address) {
		ep->reply[0] = ep->configuration;
	} else if (bm == 0x81 && req == 10 && wanted == 1 && mtu3_ep0_interface(ep, index)) {
		/* Initial interface supports alternate zero only. */
	} else if (req == 0 && wanted == 2 &&
	    ((bm == 0x80 && !index) ||
	    (bm == 0x81 && mtu3_ep0_interface(ep, index)) ||
	    (bm == 0x82 && (!index || index == 0x80 || mtu3_ep0_bulk(ep, index))))) {
		/* Initial bus-powered device, no remote wakeup or EP0 halt. */
	} else return r;
	r.kind = MTU3_EP0_IN;
	r.bytes = ep->reply;
	r.length = wanted;
	return r;
}
#endif
