/* eCash: CashAddr decoding, the real time target against values taken from a
 * Bitcoin ABC 0.34.6 node on mainnet, and the template fields. */
#include "config.h"

#include <fenv.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libckpool.h"
#include "ecash.h"

static int fails;

static void check(const int cond, const char *what)
{
	if (!cond) {
		fprintf(stderr, "FAIL: %s\n", what);
		fails++;
	}
}

static void addr(const char *address, const char *script_hex)
{
	char txn[32], hex[80] = "";
	int len = ecash_address_to_txn(txn, address), i;

	for (i = 0; i < len; i++)
		sprintf(hex + i * 2, "%02x", (unsigned char)txn[i]);
	check(!strcmp(hex, script_hex), address);
}

/* getblocktemplate of block 978681, 272 seconds after the previous block */
static const char *gbt_main =
	"{\"bits\":\"190092c9\",\"coinbasevalue\":312500597,"
	"\"coinbasetxn\":{\"minerfund\":{\"addresses\":[\"ecash:prfhcnyqnl5cgrnmlfmms675w93ld7mvvqd0y8lz07\"],"
	"\"minimumvalue\":100000191},\"stakingrewards\":{\"payoutscript\":{"
	"\"hex\":\"76a91455db22dd5c60ad01bfd1c0e8f7b944ed628bc26888ac\"},\"minimumvalue\":31250059}},"
	"\"rtt\":{\"prevheadertime\":[1796518067,1796517782,1796516691,1796513391,1796511396],"
	"\"prevbits\":\"19009301\",\"nodetime\":1796518339,\"nexttarget\":\"1855d80b\"}}";

static bool parse(struct ecash_work *ew, const char *json, uint64_t value)
{
	yyjson_doc *doc = yyjson_read(json, strlen(json), 0);
	bool ret;

	if (!doc) {
		check(0, "test json");
		return false;
	}
	ret = ecash_parse_template(ew, yyjson_doc_get_root(doc), value, "190092c9");
	yyjson_doc_free(doc);
	return ret;
}

int main(void)
{
	struct ecash_work ew;
	double d0, d1, prev;
	int64_t t;

	/* ckpool makes these fatal */
	feenableexcept(FE_DIVBYZERO | FE_INVALID);

	/* Addresses */
	addr("ecash:qp2akgkat3s26qdl68qw3aaegnkk9z7zdqr05m4m7v", "76a91455db22dd5c60ad01bfd1c0e8f7b944ed628bc26888ac");
	addr("qp2akgkat3s26qdl68qw3aaegnkk9z7zdqr05m4m7v", "76a91455db22dd5c60ad01bfd1c0e8f7b944ed628bc26888ac");
	addr("ECASH:QP2AKGKAT3S26QDL68QW3AAEGNKK9Z7ZDQR05M4M7V", "76a91455db22dd5c60ad01bfd1c0e8f7b944ed628bc26888ac");
	addr("ecash:prfhcnyqnl5cgrnmlfmms675w93ld7mvvqd0y8lz07", "a914d37c4c809fe9840e7bfa77b86bd47163f6fb6c6087");
	/* One wrong character, mixed case, another chain's address, junk */
	addr("ecash:qp2akgkat3s26qdl68qw3aaegnkk9z7zdqr05m4m7x", "");
	addr("ecash:Qp2akgkat3s26qdl68qw3aaegnkk9z7zdqr05m4m7v", "");
	addr("Ecash:qp2akgkat3s26qdl68qw3aaegnkk9z7zdqr05m4m7v", "");
	addr("bitcoincash:qqzzfl7t96ttp6lg6ryvwl25446afsec3gtnr0v98s", "");
	addr("qqzzfl7t96ttp6lg6ryvwl25446afsec3gtnr0v98s", "");
	addr("1KZ7CuT2u29drXsLsayTcW6ucwCmqLf8o", "");
	addr("bc1qavkkpqsu7sagplrt4x90u023tljj3hdvn0tlw9", "");
	addr("ecash:qp2akgkat3s26qdl68qw3aaegnkk9z7zdqr05m4m7v ", "");
	addr(" ecash:qp2akgkat3s26qdl68qw3aaegnkk9z7zdqr05m4m7v", "");
	addr("ecash:ecash:qp2akgkat3s26qdl68qw3aaegnkk9z7zdqr05m4m7v", "");
	addr(":qp2akgkat3s26qdl68qw3aaegnkk9z7zdqr05m4m7v", "");
	addr("ecash:", "");
	addr("", "");
	addr("pippo", "");

	/* Template: our RTT must equal the node's for the node's own instant,
	 * or the local computation is switched off (windows == 0) */
	check(parse(&ew, gbt_main, 312500597), "mainnet template accepted");
	check(ew.minerfund_amount == 100000191 && ew.minerfund_txnlen == 23, "miner fund output");
	check(ew.staking_amount == 31250059 && ew.staking_txnlen == 25, "staking reward output");
	check(ew.windows == 5, "local RTT agrees with the node");
	check(ew.rtt_diff > ew.nbits_diff * 1.70 && ew.rtt_diff < ew.nbits_diff * 1.72, "RTT 1.71 times nbits at 272 s");
	d0 = ecash_rtt_diff_at(&ew, 1796518339);
	check(fabs(d0 - ew.rtt_diff) < ew.rtt_diff * 0.0001, "RTT at node time");
	/* Only ever easier as time passes, and never below nbits */
	prev = d0;
	for (t = 1796518339; t < 1796518339 + 4000; t++) {
		d1 = ecash_rtt_diff_at(&ew, t);
		if (d1 > prev || d1 < ew.nbits_diff) {
			check(0, "RTT monotonic and floored at nbits");
			break;
		}
		prev = d1;
	}
	check(prev == ew.nbits_diff, "RTT decays to nbits");
	check(ecash_rtt_diff_at(&ew, 1796518339 + 200000) == ew.nbits_diff, "RTT long after");
	/* Just after a block the RTT is far harder than nbits */
	check(ecash_rtt_diff_at(&ew, 1796518067 + 5) > ew.nbits_diff * 1000, "RTT 5 s after a block");
	/* A solve is never asked for more than the template did */
	check(ecash_block_diff(&ew, ew.rtt_diff) <= ew.rtt_diff, "block diff capped by the template");
	check(ecash_block_diff(&ew, ew.rtt_diff) >= ew.nbits_diff, "block diff floored at nbits");

	/* A node's RTT we cannot reproduce is used as it is */
	check(parse(&ew, "{\"coinbasetxn\":{},\"rtt\":{\"prevheadertime\":[1796518067,1796517782,1796516691,"
		    "1796513391,1796511396],\"prevbits\":\"19009301\",\"nodetime\":1796518339,"
		    "\"nexttarget\":\"1840d80b\"}}", 312500597), "template with odd RTT accepted");
	check(ew.windows == 0 && ew.rtt_diff > 0, "odd RTT: node value only");
	check(ecash_block_diff(&ew, 123.) == 123., "odd RTT: template difficulty");

	/* No RTT (-enablertt=0), no mandatory outputs */
	check(parse(&ew, "{\"coinbasetxn\":{}}", 312500597), "bare template accepted");
	check(!ew.windows && !ew.rtt_diff && !ew.minerfund_amount && !ew.staking_amount, "bare template empty");

	/* Not a Bitcoin ABC template, and outputs that cannot be built */
	check(!parse(&ew, "{\"bits\":\"190092c9\"}", 312500597), "no coinbasetxn refused");
	check(!parse(&ew, "{\"coinbasetxn\":{\"minerfund\":{\"addresses\":[\"bitcoincash:qqzzfl7t96ttp6lg6ryvwl25446afsec3gtnr0v98s\"],"
		     "\"minimumvalue\":1}}}", 312500597), "bad miner fund address refused");
	check(!parse(&ew, "{\"coinbasetxn\":{\"stakingrewards\":{\"payoutscript\":{\"hex\":\"76a9zz\"},"
		     "\"minimumvalue\":1}}}", 312500597), "bad staking script refused");
	check(!parse(&ew, gbt_main, 131250250), "outputs above the coinbase value refused");

	if (fails) {
		fprintf(stderr, "%d eCash checks failed\n", fails);
		return 1;
	}
	return 0;
}
