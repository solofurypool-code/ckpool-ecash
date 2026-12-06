/*
 * Copyright 2026 SoloFury (solofury.com)
 *
 * eCash (XEC) mining support for ckpool. The consensus rules implemented here
 * are those of Bitcoin ABC; the coinbase layout follows Bitcoin ABC's
 * ecash-ckpool-solo.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation; either version 3 of the License, or (at your option)
 * any later version.  See COPYING for more details.
 */

#include "config.h"

#include <inttypes.h>
#include <math.h>
#include <string.h>
#include <time.h>

#include "libckpool.h"
#include "ecash.h"

/*
 * CashAddr
 */

static const char cashaddr_charset[] = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";

/* Never mixed with the Bitcoin Cash prefixes: the payload encoding is the
 * same, the checksum and the chain are not. */
static const char *const ecash_prefixes[] = {"ecash", "ectest", "ecregtest"};
#define ECASH_PREFIXES 3

static uint64_t cashaddr_polymod(const uint8_t *v, size_t len)
{
	static const uint64_t gen[5] = {0x98f2bc8e61ULL, 0x79b76d99e2ULL, 0xf33e5fb3c4ULL,
					0xae2eabe2a8ULL, 0x1e4f43e470ULL};
	uint64_t c = 1;
	size_t i;
	int j;

	for (i = 0; i < len; i++) {
		uint8_t c0 = c >> 35;

		c = ((c & 0x07ffffffffULL) << 5) ^ v[i];
		for (j = 0; j < 5; j++) {
			if (c0 & (1 << j))
				c ^= gen[j];
		}
	}
	return c ^ 1;
}

static bool cashaddr_checksum_ok(const char *prefix, const uint8_t *payload, size_t payload_len)
{
	uint8_t data[16 + 1 + 64];
	size_t plen = strlen(prefix), i;

	if (plen > 16 || payload_len > 64)
		return false;
	for (i = 0; i < plen; i++)
		data[i] = prefix[i] & 0x1f;
	data[plen] = 0;
	memcpy(data + plen + 1, payload, payload_len);
	return cashaddr_polymod(data, plen + 1 + payload_len) == 0;
}

int ecash_address_to_txn(char *p2h, const char *addr)
{
	const char *sep, *body;
	uint8_t payload[64], data[21];
	size_t len, i, n = 0;
	bool lower = false, upper = false, found = false;
	uint32_t acc = 0;
	int bits = 0, type;

	if (!addr)
		return 0;
	sep = strchr(addr, ':');
	body = sep ? sep + 1 : addr;
	len = strlen(body);
	/* 1 version byte + 20 hash bytes = 34 symbols, plus 8 of checksum */
	if (len != 42)
		return 0;
	for (i = 0; i < len; i++) {
		char c = body[i];
		const char *p;

		if (c >= 'A' && c <= 'Z') {
			upper = true;
			c += 'a' - 'A';
		} else if (c >= 'a' && c <= 'z')
			lower = true;
		p = c ? strchr(cashaddr_charset, c) : NULL;
		if (!p)
			return 0;
		payload[i] = p - cashaddr_charset;
	}

	if (sep) {
		char prefix[16];
		size_t plen = sep - addr;

		if (!plen || plen >= sizeof(prefix))
			return 0;
		for (i = 0; i < plen; i++) {
			char c = addr[i];

			if (c >= 'A' && c <= 'Z') {
				upper = true;
				c += 'a' - 'A';
			} else if (c >= 'a' && c <= 'z')
				lower = true;
			else
				return 0;
			prefix[i] = c;
		}
		prefix[plen] = '\0';
		for (i = 0; i < ECASH_PREFIXES && !found; i++) {
			if (!strcmp(prefix, ecash_prefixes[i]))
				found = cashaddr_checksum_ok(prefix, payload, len);
		}
	} else {
		for (i = 0; i < ECASH_PREFIXES && !found; i++)
			found = cashaddr_checksum_ok(ecash_prefixes[i], payload, len);
	}
	/* The checksum covers the prefix in lower case; mixed case is invalid */
	if (!found || (upper && lower))
		return 0;

	/* 34 five bit symbols -> 21 bytes, with 2 zero padding bits */
	for (i = 0; i < 34; i++) {
		acc = (acc << 5) | payload[i];
		bits += 5;
		if (bits >= 8) {
			bits -= 8;
			data[n++] = (acc >> bits) & 0xff;
		}
	}
	if (n != 21 || (acc & ((1u << bits) - 1)))
		return 0;
	/* Version byte: top bit reserved, 4 type bits, 3 size bits (0 = 160) */
	if (data[0] & 0x87)
		return 0;
	type = data[0] >> 3;
	if (type == 0) {
		p2h[0] = 0x76;
		p2h[1] = 0xa9;
		p2h[2] = 0x14;
		memcpy(p2h + 3, data + 1, 20);
		p2h[23] = 0x88;
		p2h[24] = 0xac;
		return 25;
	}
	if (type == 1) {
		p2h[0] = 0xa9;
		p2h[1] = 0x14;
		memcpy(p2h + 2, data + 1, 20);
		p2h[22] = 0x87;
		return 23;
	}
	return 0;
}

/*
 * Real time target
 */

/* Block interval the RTT assumes for its 1, 2, 5, 11 and 17 block windows, and
 * its shape parameter (Bitcoin ABC src/policy/block/rtt.cpp). */
static const double rtt_span[5] = {150., 600., 2400., 6000., 9600.};
#define RTT_K 6.

double ecash_rtt_diff_at(const struct ecash_work *ew, int64_t now)
{
	const double gk = RTT_K * pow(tgamma(1. + 1. / RTT_K), RTT_K);
	double best = ew->nbits_diff;
	int i, first = 5 - ew->windows;

	if (ew->windows < 4 || ew->windows > 5 || ew->prev_diff <= 0 || best <= 0)
		return 0;
	/* target = prevtarget * factor * t^(K-1) for each window, the lowest
	 * target wins and it is capped at the block's own target. As a
	 * difficulty: the highest of the window difficulties and of nbits. */
	for (i = 0; i < ew->windows; i++) {
		int64_t dt = now - ew->prevtime[i];
		double factor, d;

		/* The node does not apply the RTT without every receive time */
		if (!ew->prevtime[i])
			return 0;
		if (dt < 1)
			dt = 1;
		/* Past a day every window is far below nbits; keeps pow() tame */
		if (dt > 86400)
			continue;
		factor = gk / pow(rtt_span[first + i], RTT_K - 1.);
		d = ew->prev_diff / (factor * pow((double)dt, RTT_K - 1.));
		if (d > best)
			best = d;
	}
	return best;
}

/* The template carries the RTT of the moment it was built and the RTT only
 * gets easier as seconds pass, so judging a solve by the template's value
 * refuses blocks the network would take. The node and avalanche have the last
 * word either way. */
double ecash_block_diff(const struct ecash_work *ew, double template_diff)
{
	double now_diff;

	if (!ew->windows)
		return template_diff;
	now_diff = ecash_rtt_diff_at(ew, (int64_t)time(NULL) + ew->clock_offset);
	if (now_diff <= 0 || now_diff > template_diff)
		return template_diff;
	return now_diff;
}

/*
 * Block template
 */

static double diff_from_bits_hex(const char *hex)
{
	char nb[4];

	if (!hex || strlen(hex) != 8 || !hex2bin(nb, hex, 4))
		return 0;
	return diff_from_nbits(nb);
}

/* Amounts and times are plain non negative integers in the template. Read them
 * as such: ckpool makes FE_INVALID fatal, so no unchecked double conversions. */
static uint64_t get_u64(yyjson_val *val)
{
	return yyjson_is_uint(val) ? yyjson_get_uint(val) : 0;
}

static bool hex_ok(const char *hex, size_t len)
{
	size_t i;

	for (i = 0; i < len; i++) {
		char c = hex[i];

		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
			return false;
	}
	return true;
}

bool ecash_parse_template(struct ecash_work *ew, yyjson_val *gbt, uint64_t coinbasevalue,
			  const char *nbits_hex)
{
	yyjson_val *cbt, *mf, *sr, *rtt, *arr;
	const char *addr, *hex;
	size_t n, i;

	memset(ew, 0, sizeof(*ew));

	cbt = yyjson_obj_get(gbt, "coinbasetxn");
	if (unlikely(!yyjson_is_obj(cbt))) {
		LOGWARNING("eCash: template has no coinbasetxn object, not a Bitcoin ABC node? Refusing it");
		return false;
	}

	mf = yyjson_obj_get(cbt, "minerfund");
	addr = yyjson_get_str(yyjson_arr_get(yyjson_obj_get(mf, "addresses"), 0));
	if (addr) {
		ew->minerfund_txnlen = ecash_address_to_txn((char *)ew->minerfund_txn, addr);
		if (unlikely(!ew->minerfund_txnlen)) {
			LOGWARNING("eCash: cannot decode miner fund address %s, refusing template", addr);
			return false;
		}
		ew->minerfund_amount = get_u64(yyjson_obj_get(mf, "minimumvalue"));
	}

	sr = yyjson_obj_get(cbt, "stakingrewards");
	hex = yyjson_get_str(yyjson_obj_get(yyjson_obj_get(sr, "payoutscript"), "hex"));
	if (hex) {
		n = strlen(hex);
		/* The script length is written as a single byte in the coinbase */
		if (unlikely(!n || n % 2 || n / 2 > sizeof(ew->staking_txn) || n / 2 > 0xfc ||
			     !hex_ok(hex, n) || !hex2bin(ew->staking_txn, hex, n / 2))) {
			LOGWARNING("eCash: invalid staking reward script %s, refusing template", hex);
			return false;
		}
		ew->staking_txnlen = n / 2;
		ew->staking_amount = get_u64(yyjson_obj_get(sr, "minimumvalue"));
	}
	if (unlikely(ew->minerfund_amount + ew->staking_amount >= coinbasevalue)) {
		LOGWARNING("eCash: miner fund %"PRIu64" + staking reward %"PRIu64" not below coinbasevalue %"PRIu64", refusing template",
			   ew->minerfund_amount, ew->staking_amount, coinbasevalue);
		return false;
	}

	/* Real time target. Absent only with -enablertt=0 on the node. */
	ew->nbits_diff = diff_from_bits_hex(nbits_hex);
	rtt = yyjson_obj_get(gbt, "rtt");
	ew->rtt_diff = diff_from_bits_hex(yyjson_get_str(yyjson_obj_get(rtt, "nexttarget")));
	ew->prev_diff = diff_from_bits_hex(yyjson_get_str(yyjson_obj_get(rtt, "prevbits")));
	arr = yyjson_obj_get(rtt, "prevheadertime");
	n = yyjson_arr_size(arr);
	if (ew->rtt_diff > 0 && ew->prev_diff > 0 && (n == 4 || n == 5)) {
		int64_t nodetime = get_u64(yyjson_obj_get(rtt, "nodetime"));
		double check;

		for (i = 0; i < n; i++)
			ew->prevtime[i] = get_u64(yyjson_arr_get(arr, i));
		ew->windows = n;
		ew->clock_offset = nodetime - (int64_t)time(NULL);
		/* Our formula must give the node's own answer for the node's
		 * own instant, or it is not used for this template. Compact
		 * targets carry three bytes: allow that rounding and no more. */
		check = ecash_rtt_diff_at(ew, nodetime);
		if (unlikely(!nodetime || check <= 0 || fabs(check - ew->rtt_diff) > ew->rtt_diff * 0.0001)) {
			if (check > 0) {
				LOGWARNING("eCash: local RTT %.3f differs from the node's %.3f, using the node's only",
					   check, ew->rtt_diff);
			}
			ew->windows = 0;
		}
	}
	return true;
}
