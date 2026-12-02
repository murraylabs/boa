# Experimental expert mixture (BXM2)

This opt-in, single-file research codec is built into `boa`. It is not a BOA
archive and does not support archive editing, solid members or metadata.
The released BOA formats and ordinary CLI paths are unchanged.

```
make -C native ARCH=64
native/boa --experimental-copy encode 64 input.txt sample.bxm copy
native/boa --experimental-copy decode 64 sample.bxm recovered.txt copy
```

The destination must not exist. Decode requires the matching budget and
feature list; both are verified against the header. The last argument is a
comma-separated feature list: `off`, `copy` (alias `on`), `order6`, `skip`,
`mask`, `word`, `sse`, `order8`, `multi`, `realign`, `relate`, `lattice`,
`sieve`, `word2`, `far`, `step`, `vote`, `mix`, `tables`, `refine`, `round1`
(the first seven together), `lean`
(`copy,multi,realign,mask,word,relate,lattice`) or `all` (every expert, without
the mixer). `multi`, `realign` and `far` extend `copy` and switch it on; `step`
extends `relate`; `tables` and `refine` extend `mix`. The best set so far is
`lean,step,vote,tables,refine`. Memory is 32..8192 MiB on x86-64.

## Model

The existing BOA context ordering, frequency and escape estimators supply a
snapshot distribution over all 256 bytes. Escape probabilities are multiplied
through the backoff chain and the impossible final escape is removed. Masses
are fractions of 2^32 with a floor of one. After decoding a byte, its winning
context and the first escape decision update the existing model. This is a
new coding path, not a bit-equivalent reimplementation of BOA's cascade:
adaptive escape updates happen after prediction, and legacy run and
match-length shortcuts are not used. Compare against both ordinary BOA and
the `off` control before attributing a change to a feature.

### Coder

BXM2 uses a 64-bit carryless range coder. BXM1 reused BOA's 16-bit coder,
whose totals are capped at 16384; giving every byte value a nonzero frequency
then reserved about 1.6% of the probability on every byte and cost 0.85% of
the output on the 10 MB test. With totals near 2^32 that floor is negligible.

### Experts

Every expert names one byte it expects next. Its confidence is not fixed: for
each situation the codec counts how often that expert has been right, and the
predicted byte receives that observed hit rate (starting from BOA's own
estimate for the byte). All other bytes are rescaled in proportion. Experts
are applied one after another; each sees the distribution left by the last.
All arithmetic is integer with explicit rounding.

| Feature | Context / source | Situation used for confidence |
| --- | --- | --- |
| `copy` | Two pointers into earlier text, found from the last 8 and 20 bytes. A pointer is kept while it predicts well and survives isolated mismatches as substitutions; four misses in eight drop it. | recent misses, run length, BOA's belief |
| `order6` | Last six bytes | consecutive hits, BOA's belief |
| `skip` | Bytes -6..-3, ignoring the last two | same |
| `mask` | Last eight bytes with every digit treated alike | same |
| `word` | Previous word and the start of the current word | same |
| `sse` | BOA's most likely byte, recalibrated | previous byte, confidence level |
| `order8` | Last eight bytes as they are (control for `mask`) | consecutive hits, BOA's belief |
| `multi` | For each copy context length, also the occurrence before the newest one | as `copy` |
| `realign` | A copy source that keeps missing, or was dropped within the last 32 bytes, is re-found up to 16 bytes either side if the 4 bytes before it equal the 4 bytes just decoded | as `copy`, plus "just realigned" |
| `relate` | The next number, computed from earlier numbers by a learned relation | relation's exact-hit streak, digit position, BOA's belief |
| `lattice` | The digits a percentage can take if it is a whole count over an earlier number | denominator's streak, how many digits remain possible, BOA's belief |
| `sieve` | For the `mask` and `word` contexts, the last three different bytes that followed, as a set: names no byte, takes probability from bytes the context has never produced | set size, consecutive hits, BOA's belief in the set |
| `word2` | Two previous words and the start of the current word | consecutive hits, BOA's belief |
| `far` | A dropped copy source may resume up to 256 bytes further on (or back as far as it has been tracked) if the 6 bytes before agree | as `realign` |
| `step` | The number at this place last time plus the step seen then (ids, years, lists) | as `relate` |
| `vote` | The byte the chain ends up favouring, recalibrated | which experts named it, whether any named another, confidence level |

Experts run in the order: `sieve`, context experts, copy experts (second
candidates, then newest; short context before long), `relate`, `lattice`,
`vote`, `sse`.

### Mixer

The experts above each name one byte and override BOA. That cannot help where
no single byte is likely, which is where two thirds of the output goes (see
the third round below). `mix` blends complete opinions instead. The byte is
coded as eight yes/no decisions down a binary tree. At each decision every
input states its log-odds for the next bit, a weighted sum of those gives the
coded probability, and after the bit is known the weights move a little toward
the inputs that were right. The inputs are:

- the expert chain's final distribution, with weight one at the start, so the
  mixer begins exactly where the chain ends;
- plain BOA's distribution;
- each BOA context length (0 to 5 bytes) on its own, as raw frequencies;
- each expert that names a byte, separately, at its learned confidence;
- with `tables`, six hashed contexts BOA does not have, each remembering up to
  four bytes with 4-bit counts (a hit adds one, the others above two are
  roughly halved): the last six bytes; the last eight with digits alike; the
  previous word and the start of this one; this word alone; the two previous
  words; the previous word and the last three bytes.

Counts become log-odds through a learned table per input and bit position (how
often was the bit set when the two branch counts looked like this, and was the
context one-valued?), started from the counts' own estimate. Four sets of
weights are selected by different circumstances: the bits of the byte so far;
BOA's starting context length with how many experts back the favourite byte;
the previous byte; and how far into a word we are with how much the word table
knows. A small second mixer blends the four results. `refine` then corrects
the probability with two tables keyed by the previous one and three bytes,
each holding 33 points along the log-odds axis.

Learned-weight mixing of bit predictions is the established technique of the
PAQ family; nothing about it is new here. What differs is what is fed in:
whole byte distributions from a PPM model and from experts with their own
learned confidence. The logarithm and its inverse are tables built by integer
squaring at start-up, so encoder and decoder agree on every host.

### Number experts

Nothing in `relate` or `lattice` knows a template. A number is digits with
optional thousands commas and one decimal point, not glued to a letter. The
place a number appears is identified by the 16 bytes before it, with every
number collapsed to a single `0`. For each place the codec keeps candidate
relations to the previous twelve numbers and counts how often each has
reproduced the printed number exactly:

- a learned multiple of one earlier number (repeats, unit conversions);
- a learned multiple of the quotient of two earlier numbers (densities,
  shares), and the same for 100 minus the number;
- the difference of two earlier numbers;
- 100 minus the sum of the last one to six numbers.

Multipliers are estimated as a ratio of running sums, so they sharpen with
every article. The relation with the longest streak predicts the next number
character by character, in the format last seen at that place, for as long as
what has been written agrees with it. `lattice` learns, per place, which of
the previous 24 numbers a percentage is a whole count of, and then shares the
probability among only the digits such a count can produce. Values are
integers in millionths; no floating point is used.

There is no lookahead, pretraining, or transmitted reference address. The
copy design follows Cao et al., *A Simple
Statistical Algorithm for Biological Sequence Compression* (2007),
https://allisons.org/ll/Publications/2007DCC/preprint.pdf .

## Budget and format

One quarter of the requested model budget is reserved for the copy history and
its two position tables; the remaining whole MiB go to BOA's extended-memory
allocator. Every feature list, including `off`, reserves the same capacity.
Ring and table lengths are powers of two rounded DOWN to stay within the
reserve; an 8 GiB budget keeps 1 GiB of history. The context experts each use
a 16 MiB table, each `sieve` context a 32 MiB table, the number experts share
one 16 MiB table, `multi` doubles the copy position tables, and `tables` adds
six 32 MiB tables; none of these is counted in the budget (`all` at a
64 MiB budget peaks at 172 MB resident; the mixer's tables add 192 MiB). They are screening experiments, and a
feature that earns its place must be given accounted memory before any claim
is made. The model budget does not include process/runtime
overhead or stdio.

The 24-byte header is `BXM2` followed by five uint32 little-endian fields:
model budget MiB, original byte length, CRC32, feature bits, payload length.
A length mismatch or CRC failure rejects the file and removes unfinished
output. Files must be below 2 GiB. BXM2 is experimental, cannot read BXM1, and
has no compatibility promise across future changes.

## Quick experiments

```
python3 tests/copy_mixer.py
python3 scripts/experiment.py                 # best experts, mixer alone, both
python3 scripts/experiment.py copy,mask word  # chosen feature sets
python3 scripts/experiment.py --megabytes 32 --verify all
```

`scripts/experiment.py` encodes three slices of `corpus/enwik9` (or
`$BOA_ENWIK9`): the start of the file, the bot-written census block at 500 MB,
and later general text at 800 MB. It reports each feature set against the
`off` control and caches results by binary hash, so only new feature sets cost
time. Small samples understate anything that needs long history.

## Results (three 8 MB enwik9 slices, 64 MiB model budget)

Change in compressed size against `off`. Plain BOA is shown for reference.

| Features | start | census | late | total bytes | total |
|---|---:|---:|---:|---:|---:|
| plain BOA | -0.52% | +3.99% | -0.20% | 4,243,005 | +0.35% |
| off | 0 | 0 | 0 | 4,228,039 | 0 |
| copy | -1.45% | -10.09% | -2.94% | 4,082,146 | -3.45% |
| order6 | -1.40% | -2.20% | -2.10% | 4,152,208 | -1.79% |
| skip | -0.01% | +0.06% | -0.61% | 4,218,510 | -0.23% |
| mask | -2.19% | -7.55% | -3.38% | 4,078,701 | -3.53% |
| word | -1.38% | -1.46% | -1.48% | 4,167,549 | -1.43% |
| sse | +0.07% | -2.23% | -0.05% | 4,212,813 | -0.36% |
| round1 (the seven above) | -3.02% | -13.66% | -4.98% | 3,994,070 | -5.53% |
| order8 | -1.45% | -4.61% | -2.41% | 4,129,091 | -2.34% |
| multi | -1.73% | -11.83% | -3.41% | 4,056,910 | -4.05% |
| realign | -1.89% | -11.40% | -3.74% | 4,051,615 | -4.17% |
| multi,realign | -2.21% | -13.06% | -4.28% | 4,025,223 | -4.80% |
| relate | -0.11% | -1.37% | -0.23% | 4,212,663 | -0.36% |
| lattice | 0.00% | -0.99% | 0.00% | 4,221,074 | -0.16% |
| relate,lattice | -0.11% | -2.34% | -0.23% | 4,205,826 | -0.53% |
| round1,multi,realign | -3.44% | -15.86% | -5.74% | 3,958,405 | -6.38% |
| round1,relate,lattice | -3.11% | -15.31% | -5.10% | 3,978,871 | -5.89% |
| all | -3.48% | -17.58% | -5.83% | 3,943,980 | -6.72% |
| copy,multi,realign,mask,word,relate,lattice | -3.60% | -17.13% | -5.89% | 3,944,118 | -6.72% |

What the second round settled:

- Treating digits alike is a real gain, not just a longer context: `mask`
  beats the plain eight-byte control by 1.2 points (2.9 on the census slice).
- A second copy candidate and realignment are each worth about 0.6 to 0.7
  points over `copy` and mostly add up (1.35 together).
- The number experts are worth 2.3% on census text and little elsewhere. They
  keep most of that on top of everything else (census -13.66% to -15.31%).
- `order6`, `skip`, `sse` and `order8` add nothing once the others are
  present: the seven-feature set in the last row matches `all`.

### Third round

Each idea added to `lean` (3,944,118 bytes, -6.72%):

| Features | start | census | late | total bytes | total |
|---|---:|---:|---:|---:|---:|
| lean | -3.60% | -17.13% | -5.89% | 3,944,118 | -6.72% |
| lean,sieve | -3.49% | -17.83% | -5.78% | 3,942,789 | -6.75% |
| lean,word2 | -3.59% | -17.36% | -5.88% | 3,942,772 | -6.75% |
| lean,far | -3.59% | -17.02% | -5.90% | 3,944,769 | -6.70% |
| lean,step | -3.65% | -17.54% | -6.00% | 3,938,414 | -6.85% |
| lean,sieve,word2,far,step | -3.51% | -18.30% | -5.87% | 3,937,716 | -6.87% |
| lean,vote | -3.89% | -18.66% | -6.34% | 3,920,409 | -7.28% |
| lean,step,vote | -3.94% | -19.04% | -6.45% | 3,914,998 | -7.40% |

- `vote` is the only clear gain (0.56 points): knowing which experts agree
  carries information the one-after-another chain loses. It is a table, not a
  learned-weight mixer; this result is the case for building one.
- `step` is small but positive everywhere. `sieve` and `word2` help census
  text and cost about as much on prose. `far` does nothing.

Where the output goes, measured on the `start` slice with `lean,step`
(1,818 KB; `late` is within two points on every line):

| Situation | bytes | share of output |
|---|---:|---:|
| Some expert named the right byte | 57% | 19% |
| No expert named anything | 11% | 14% |
| Every expert that spoke was wrong | 32% | 67% |

Two thirds of the output is spent on a third of the bytes: those that are
new at that point, where BOA gives the true byte more than two bits and no
copy or context expert can name it. Experts that name one byte have little
left to win; wrong guesses also cost about 4% of the output. Further gains
have to come from the quality of the whole distribution on those bytes.

### Larger slices and budget

Three 32 MB slices (same offsets), change against `off` at the same budget:

| Budget | Features | start | census | late | total bytes | total |
|---|---|---:|---:|---:|---:|---:|
| 64 MiB | off | 0 | 0 | 0 | 17,156,711 | 0 |
| 64 MiB | lean | -4.98% | -17.95% | -6.61% | 15,852,840 | -7.60% |
| 64 MiB | lean,step,vote | -5.35% | -19.99% | -7.13% | 15,735,045 | -8.29% |
| 512 MiB | off | 0 | 0 | 0 | 16,761,974 | 0 |
| 512 MiB | lean | -4.80% | -17.86% | -6.51% | 15,506,424 | -7.49% |
| 512 MiB | lean,step,vote | -5.26% | -19.96% | -7.11% | 15,377,466 | -8.26% |

The gains grow with slice length (7.40% at 8 MB, 8.29% at 32 MB) and do not
shrink with eight times the budget. This is a weak test of large budgets:
at 32 MB the control itself gains only 2.3% from the extra memory, so BOA is
not yet short of memory at this size.

### Fourth round: the mixer

Same three 8 MB slices, 64 MiB budget, change against `off`:

| Features | start | census | late | total bytes | total |
|---|---:|---:|---:|---:|---:|
| lean,step,vote (best without the mixer) | -3.94% | -19.04% | -6.45% | 3,914,998 | -7.40% |
| mix | -3.97% | -8.86% | -5.72% | 3,997,941 | -5.44% |
| tables | -10.94% | -19.24% | -13.59% | 3,664,930 | -13.32% |
| lean,step,vote,mix | -8.52% | -26.01% | -12.15% | 3,686,680 | -12.80% |
| lean,step,vote,tables | -12.17% | -28.36% | -15.75% | 3,542,424 | -16.22% |
| lean,step,vote,tables,refine | -12.99% | -29.45% | -16.50% | 3,506,837 | -17.06% |
| tables,refine (final build) | -13.00% | -24.79% | -15.76% | 3,551,208 | -16.01% |
| lean,step,vote,tables,refine (final build) | -13.94% | -30.73% | -17.39% | 3,465,351 | -18.04% |

- Mixing BOA's own context lengths (`mix` alone) is worth 5.4%: weighting the
  lengths by circumstance beats backing off through them.
- The count tables are the larger half. `tables` with no expert at all
  (-13.3%) beats every expert set from the first three rounds (-7.4%).
- The experts still add two points on top in the final build (six on census
  text, about one on prose), so the two are complementary: the mixer fixes
  the uncertain bytes, the experts the predictable ones.
- `refine` is worth 0.8 points.

The first six rows were measured before the last tuning steps (the two extra
tables, per-bit calibration and the two extra weight sets in the screening
table below); the "final build" rows are the code in the tree. For
orientation, on the same three slices `xz -9e` gives 4,760,584 bytes and
`bzip2 -9` 5,033,223.

Cost, measured alone on the 8 MB `start` slice: the final set takes 193 s
(24 microseconds per byte) against 76 s for `off`, and peaks at 348 MB
resident with a 64 MiB model budget, because none of the tables is counted.
Sizes come from encodes; the same build passes the round-trip tests and
decodes a 2 MB wiki slice back exactly.

Screening on 2 MB slices (start, census) decided the details. Changes in
output size, each against the configuration before it:

| Change | start | census |
|---|---:|---:|
| counts calibrated by a learned table instead of used directly | -0.9% | |
| unobserved table entries decay | -0.9% | |
| faster weight learning (rate 6 to 32) | -0.8% | |
| each naming expert as its own input | 0.0% | -0.6% |
| `refine` | -0.6% | -0.7% |
| table: two previous words | -0.1% | -0.5% |
| table: previous word and three bytes | -0.1% | -0.2% |
| calibration per bit position | -0.1% | -0.1% |
| weight set by previous byte and bits so far | -0.3% | -0.6% |
| weight set by position in word | -0.2% | -0.1% |
| tables tried and dropped: last eight bytes; bytes -5..-2 | 0.0% | 0.0% |

Removing one table at a time from the first four cost: this word alone 2.8%
(start) and 1.5% (census); digits alike 0.2% and 1.1%; previous word 0.2% and
0.2%; last six bytes under 0.1%. The context that matters most is the one
that treats a word as a unit, not the longer byte context. The learning rate
was chosen on 2 MB; halving it is 0.13% worse on the 8 MB slices (3,469,719
bytes), so it holds at that size. Longer inputs are untested.

The second-round build reproduced every first-round size byte for byte, the
third-round builds reproduced `lean` and `lean,step`, and the fourth-round
build reproduced `lean,step,vote`.
These sizes are from encodes only. Round trips are verified by
`tests/copy_mixer.py` (all features, including templated numbers) under
AddressSanitizer and UBSan, and the first-round `copy` and `all` sets were
also decoded on 2 MB slices. Run alone, an 8 MB slice takes 65 s with `off`
and 106 s with `all` to encode (about 8 and 13 microseconds per byte; plain
BOA takes about 3). Full enwik9 has not been run, and nothing here has been
confirmed beyond 8 MB slices.

On the earlier 10 MB prefix test (64 MiB), BXM1 gave 2,409,349 bytes with
copies off and 2,396,091 with copies on, against 2,381,729 for plain BOA.
The first BXM2 build gave 2,396,836 and 2,357,750: copy mode moved from 0.60%
larger than plain BOA to 1.01% smaller. `validation/copy-mixer.json` records
the superseded BXM1 run.
