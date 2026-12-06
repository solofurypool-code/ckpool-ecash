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

#ifndef ECASH_H
#define ECASH_H

#include <stdbool.h>
#include <stdint.h>

#include "yyjson.h"

/* The eCash parts of one block template. All zero on any other coin. */
struct ecash_work {
	/* Outputs the template makes mandatory. A block without them is
	 * rejected by the network. */
	uint64_t minerfund_amount;
	unsigned char minerfund_txn[32];
	int minerfund_txnlen;
	uint64_t staking_amount;
	unsigned char staking_txn[128];
	int staking_txnlen;

	/* Real time target (RTT), as difficulties. */
	double rtt_diff;	/* rtt.nexttarget: the RTT when the template was built */
	double nbits_diff;	/* bits: the RTT is never easier than this */
	double prev_diff;	/* rtt.prevbits */
	int64_t prevtime[5];	/* rtt.prevheadertime, on the node's clock */
	int windows;		/* entries above; 0 = no local RTT, use rtt_diff */
	int64_t clock_offset;	/* node clock minus ours when the template was read */
};

/* Decode an eCash CashAddr (prefix ecash, ectest or ecregtest; the prefix may
 * be omitted) into its output script. Only P2PKH and P2SH with a 160 bit hash
 * are accepted, which is all the network pays to. Returns the script length
 * (25 or 23) or 0 if addr is not a valid eCash address. */
int ecash_address_to_txn(char *p2h, const char *addr);

/* Read the eCash fields of a getblocktemplate result. Returns false if the
 * template must not be mined on: no coinbasetxn object (not a Bitcoin ABC
 * node), or a miner fund or staking reward output that cannot be built. */
bool ecash_parse_template(struct ecash_work *ew, yyjson_val *gbt, uint64_t coinbasevalue,
			  const char *nbits_hex);

/* The RTT as a difficulty at node time now, from the template's own inputs.
 * Mirrors GetNextRTTWorkRequired() in Bitcoin ABC. Returns 0 if it cannot be
 * computed. */
double ecash_rtt_diff_at(const struct ecash_work *ew, int64_t now);

/* The difficulty a block solve must meet at this moment. template_diff is the
 * difficulty the template asked for when it was built (the workbase's network
 * difficulty); the result is never above it and never below nbits. */
double ecash_block_diff(const struct ecash_work *ew, double template_diff);

#endif /* ECASH_H */
