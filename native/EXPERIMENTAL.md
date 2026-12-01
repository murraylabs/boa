# Exact-copy mixture experiment (BXM1)

This opt-in, single-file research codec is built into `boa`. It is not a BOA
archive and does not support archive editing, solid members or metadata.
The released BOA formats and ordinary CLI paths are unchanged.

```
make -C native ARCH=64
native/boa --experimental-copy encode 64 input.txt sample.bxm on
native/boa --experimental-copy decode 64 sample.bxm recovered.txt on
```

The destination must not exist. Decode requires the matching budget and mode;
both are verified against the header. Use `off` on both commands for the
copy-disabled ablation. Memory is 32..8192 MiB on x86-64.

## Model

The existing BOA context ordering, frequency and escape estimators supply a
snapshot distribution over all 256 bytes. Escape probabilities are multiplied
through the backoff chain, the impossible final escape is removed, and the
result is quantized with a positive floor for every byte. After decoding a byte,
its winning context and the first escape decision update the existing model.
This is a new coding path, not a bit-equivalent reimplementation of BOA's
cascade: adaptive escape updates happen after prediction, and legacy run and
match-length shortcuts are not used. Compare against both ordinary BOA and
the copy-disabled path before attributing a change to the copy experts.

Three hash tables retain the most recent positions following 4-, 8- and
16-byte contexts. Every hash match is verified against a circular byte history.
Sources must lie entirely within decoded, retained history. Each active expert
assigns 15/16 probability to its predicted byte and 1/16 to the base model.
An unavailable expert uses the base distribution. There is no lookahead,
pretraining, insertion/deletion alignment, or transmitted reference address.

Four integer weights mix BOA and the three experts. A Bayesian likelihood
update follows each symbol, with 1/64 uniform sharing to let a poorly performing
expert recover. All rounding is explicit integer division; the remainder goes
to BOA. This is a simple fixed-share mixture, not CTW. The model is inspired by
Cao et al., *A Simple Statistical Algorithm for Biological Sequence Compression*
(2007), https://allisons.org/ll/Publications/2007DCC/preprint.pdf .

## Budget and format

One eighth of the requested model budget is reserved for copy history/indexes;
the remaining whole MiB go to BOA's extended-memory allocator. Both on/off
controls reserve the same capacity. Ring/table lengths are powers of two
rounded DOWN to stay within the reserve. The model budget does not include
process/runtime overhead, stdio or ordinary BOA's input mapping; benchmarks
report total peak RSS separately. It is not a hard process-memory limit.

The 24-byte header is `BXM1` followed by five uint32 little-endian fields:
model budget MiB, original byte length, CRC32, copy enabled (0/1), payload length.
The payload uses BOA's 16-bit arithmetic coder. A length mismatch or CRC failure
rejects the file and removes unfinished output. Files must be below 2 GiB.
BXM1 is experimental and has no compatibility promise across future changes.

## Reproduce

```
python3 tests/copy_mixer.py
python3 scripts/benchmark_copy.py --bytes 10000000 --memory 64
```

The benchmark compares full output sizes (including differing container
headers), encode/decode wall time and peak RSS, and checks SHA-256 of decoded
bytes. It uses a prefix of corpus/enwik9; these are not full-enwik9 results.
The straightforward 256-symbol distribution construction prioritizes readable
code over speed. A compressed-size improvement is not assumed.

## Initial result (10 MB enwik9 prefix, 64 MiB model budget)

| Mode | Archive bytes | Encode s | Decode s | Encode / decode peak RSS KiB |
|---|---:|---:|---:|---:|
| Plain BOA | 2,381,730 | 20.52 | 20.08 | 76,680 / 67,012 |
| Experiment, copies off | 2,409,349 | 118.13 | 121.02 | 62,428 / 62,428 |
| Experiment, copies on | 2,396,091 | 124.12 | 124.97 | 65,368 / 65,500 |

All decodes matched SHA-256. Copies saved 13,258 bytes against the ablation
(0.55%), but the experiment remained 14,361 bytes larger than plain BOA
(0.60%) and roughly six times slower. This is not a demonstrated improvement
over BOA. See `validation/copy-mixer.json`. Timings are single local runs;
full enwik9 has not been tested with this experimental codec.
