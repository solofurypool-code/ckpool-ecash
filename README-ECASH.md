# eCash (XEC) mining

ckpool can mine eCash on a [Bitcoin ABC](https://www.bitcoinabc.org/) node,
over Stratum V1 and Stratum V2, in pool or solo (`-B`) mode. Everything
described here is off unless eCash mode is turned on, with `-x` / `--ecash`
on the command line or `"ecash": true` in the configuration.

The coinbase layout follows Bitcoin ABC's
[ecash-ckpool-solo](https://github.com/Bitcoin-ABC/ecash-ckpool-solo) and is
checked against it output by output. The Stratum V2 side is ckpool's own.

## What eCash mode does

**Miner fund and staking reward.** The block template of a Bitcoin ABC node
names two outputs every block must carry (`coinbasetxn.minerfund` and
`coinbasetxn.stakingrewards`). They are added to the coinbase after the
miner's output and the donation output, miner fund first. A block without
them is rejected by the network. A template with no `coinbasetxn` object at
all is refused: it did not come from a Bitcoin ABC node.

**Real time target.** On eCash a block must meet the real time target (RTT),
which is much harder than the block's `bits` just after a block and relaxes
to it over the following minutes. The template gives the RTT of the moment it
was built (`rtt.nexttarget`). Testing a solve against that value is too
strict: by the time a share arrives, seconds later, the network asks for
less, and a pool that keeps the template's value throws valid blocks away.
ckpool recomputes the RTT for the moment of each share from the template's
own inputs (`rtt.prevheadertime`, `rtt.prevbits`), the way
`GetNextRTTWorkRequired()` does in the node. For every template the formula
is first checked against the node's own `nexttarget` at the node's own time;
if the two differ, the node's value is used unchanged for that template and a
warning is logged.

**Addresses.** Usernames (in solo mode), `btcaddress` and `donaddress` must
be eCash CashAddr: prefix `ecash`, `ectest` or `ecregtest`, which may be
omitted, P2PKH or P2SH. The checksum is verified locally and the address is
then confirmed by the node. Legacy base58 addresses are refused although the
node still calls them valid, as are Bitcoin and Bitcoin Cash addresses.

**No preciousblock.** A solved block is submitted and never forced ahead with
`preciousblock`: if avalanche rejected it, pushing it would leave the pool
mining a chain the network has discarded.

**Stratum V2.** SV2 channels take their coinbase parts and their block test
from the same work as SV1, so both protocols produce the same outputs and
apply the same target. Standard and extended channels both work. Job
declaration has not been tried on eCash. Proxy modes and `ipcmining` are
refused in eCash mode.

## Building

The same as ckpool (see the main README); for Stratum V2, libsodium is needed:

```
sudo apt install build-essential yasm autoconf automake libtool pkgconf \
	libzmq3-dev libsodium-dev
git clone https://github.com/solofurypool-code/ckpool-ecash.git
cd ckpool-ecash
./autogen.sh && ./configure && make
make check
src/ckpool -B -x -c ckpool.ecash.conf
```

`-B` is solo mode: each miner's username is the eCash address that block
rewards are paid to. Without `-B`, ckpool pays the block to `btcaddress`.

## Configuration

```
{
"btcd" : [
	{
		"url" : "127.0.0.1:8332",
		"auth" : "user",
		"pass" : "pass",
		"notify" : true
	}
],
"ecash" : true,
"btcaddress" : "ecash:qq...",
"btcsig" : "/my pool/",
"donation" : 1.0,
"donaddress" : "ecash:qq...",
"serverurl" : [ "0.0.0.0:3333" ],
"sv2url" : [ "0.0.0.0:3336" ],
"sv2_authority_key" : "/var/lib/ckpool/sv2_authority.key",
"sv2_static_key" : "/var/lib/ckpool/sv2_static.key",
"logdir" : "/var/log/ckpool"
}
```

`"donaddress"` : eCash mode only. The address the `donation` percentage is
paid to, which is how a pool takes its fee. The address built into ckpool is
a Bitcoin address and does not exist on eCash, so without this key no
donation output is made. The percentage is taken from what is left after the
miner fund and the staking reward. On Bitcoin the key is ignored.

A Bitcoin ABC node with its default settings is enough: `-enablertt` is on
by default and the miner fund and staking reward fields come with the
template. For new block notifications set `"zmqblock"` to the node's
`zmqpubhashblock` address: ckpool's default, `tcp://127.0.0.1:28332`, may be
another coin's node on a machine that runs several. See the main
README for the other keys and for the Stratum V2 ones.

ckpool treats every listening port above 4000 as a high difficulty port,
for Stratum V1 and V2 alike: miners on it start at, and never go below,
`highdiff`, which defaults to 1000000. For small miners on such a port set
`"highdiff"` to the floor you want, or listen on a port up to 4000.

Miners connect to Stratum V2 with
`stratum2+tcp://host:port/<authority key>`; the key is printed in the log at
startup. Keep `sv2_authority_key` and `sv2_static_key` on a permanent path,
or the key changes at each restart.

Firmware with separate fields asks for host, port and authority key apart.
On AxeOS (2.14 or later) choose Stratum V2 and also tick **Require
Authentication**: the miner then refuses any server whose certificate is not
signed by the authority key, instead of only encrypting the connection.

## What miners will see

Firmware that shows the coinbase of the job, such as AxeOS, was written for
Bitcoin: it shows the four outputs with Bitcoin style addresses and "BTC"
amounts. The scripts are the eCash ones and the amounts are in satoshis of
XEC; only the display is Bitcoin's.

ckpool acknowledges Stratum V2 shares in batches, up to a second apart, so a
miner that shows the time to the share reply shows about a second more than
the network delay. Shares are tested, and blocks submitted, as they arrive.

## Testing

`make check` runs `test/ecash`: address decoding, the template fields, and
the real time target against values taken from a Bitcoin ABC 0.34.6 node on
mainnet.

Tested on this branch:

- `make check`: all tests pass, Stratum V2 ones included;
- on mainnet templates of a Bitcoin ABC node, the coinbase is byte for byte
  the one of a pool in production: same four outputs, same order, same
  amounts;
- the real time target recomputed by ckpool equal to the node's on every
  mainnet template seen;
- blocks solved over Stratum V1 and submitted to a test node, each with the
  four outputs and with no `preciousblock` call.

The same eCash changes, carried on SoloFury's own ckpool branch, run
SoloFury's eCash pool on mainnet. There they were also checked against
ecash-ckpool-solo on the same template, and used by a Bitaxe (AxeOS) over
Stratum V2 with extended and standard channels and with Require
Authentication on.

Not yet: a block accepted by the eCash network. Braiins OS and NerdQAxe have
not been tried.

## Credits

ckpool is by Con Kolivas. The eCash consensus rules are those of Bitcoin ABC,
whose ecash-ckpool-solo is the reference this mode was checked against.
eCash mode was written for [SoloFury](https://solofury.com).
