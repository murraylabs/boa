# BOA 0.58b reconstruction: initial findings

**Status update:** the complete native decoder, including the probability model, is now implemented. See [current model notes](PROBABILITY-MODEL.md) and [decoder usage](../native/README.md). The component descriptions below record the first reconstruction milestone.

The original BOA executable is the oracle. No original source has been recovered. `recovered/*.c` is Ghidra-generated pseudocode with inferred types, globals and function boundaries; it is not compilable original source. `src/` contains deliberately reconstructed, runnable components.

## Runnable components

* `src/boa_format.py`: reads the 0.58b container, lists members, identifies payload boundaries, and decodes stored members with CRC verification. Handles multi-file and solid container framing; it does not decode compressed members or reproduce solid model state. Returns paths as metadata and never extracts them to disk.
* `src/boa_range.py`: reconstructs the 16-bit arithmetic decoder's initialization, cumulative-frequency target, and interval update. It does not contain the probability model.
* `tests/range_oracle.py`: loads the original executable's code/data into Unicorn x86 emulation. It invokes the original functions at 0xa258, 0xa2e8 and 0xa338, intercepting only their byte-input function at 0xc7fc. It compares the Python implementation's target, code, range, byte buffer, bit position and input position after each update.
* `tests/container_checks.py`: checks parsed metadata against actual original files, decodes stored members, and tests malformed framing and stored-payload corruption.

Arithmetic differential verification passed **18 streams and 18,000 updates** with seed 58091. Streams include random bytes, EOF cases, and actual BOA payloads. Intervals are generated around the decoded target, not produced by BOA's model. This establishes agreement for these exercised arithmetic paths, not full codec equivalence. The Python interface rejects invalid/zero-width intervals instead of reproducing the original's diagnostics or undefined behavior.

Run from this folder:

```sh
python3 src/boa_format.py work/calgary_book2/A.B58
python3 tests/container_checks.py
uv venv .venv
uv pip install --python .venv/bin/python -r requirements-oracle.txt
.venv/bin/python tests/range_oracle.py
```

## Function map

Addresses are virtual addresses in the appended 32-bit image, not offsets into BOA.EXE. The source executable hash and section mapping are in `evidence/boa-layout.json`.

| Address | Current interpretation | Basis |
|---|---|---|
| 0x2dd0 | Read/validate archive signature, version, solid flag and memory setting | Pseudocode and controlled headers |
| 0x30f0 | Read member filename, timestamp, method/parameter flags, lengths, CRC | Pseudocode and parsed artifacts |
| 0xb3b4 | Read/skip variable-length attribute block | Pseudocode and DOS attribute blocks |
| 0x3c60 | Extract/test member, dispatch by method and check CRC | Pseudocode and original round trips |
| 0x4cd0 | Encode members, with fallback to storing bytes | Pseudocode and random-data archive |
| 0x95f0 | Decode stream, including repeated-byte and earlier-sequence copy branches | Static reconstruction; model not ported |
| 0x8e30 | Select context and decode next symbol, then update model | Static reconstruction only |
| 0xa65c | Decode adaptive length class plus optional uniform residual | Static reconstruction only |
| 0xa258 | Initialize arithmetic decoder from 16 MSB-first bits | Differentially tested |
| 0xa2e8 | Compute cumulative-frequency target | Differentially tested |
| 0xa338 | Consume interval and renormalize arithmetic state | Differentially tested |

## Container layout

The archive starts with `BOA`, major version 0, minor version 58, solid flag, and memory setting (1 through 15). The controlled memory sweep changes byte 6 only. A one-member solid archive changes byte 5 only in the tested case.

Each member has a NUL-terminated filename; little-endian 32-bit timestamp; a flags byte whose low six bits select the method; optional signed 16-bit parameters under bits 7 and 6 (defaults 0 and 1); original length, packed length and CRC-32 as little-endian 32-bit values; a variable-length attribute block; then the declared payload. The attribute block length includes its own length byte. Our DOS examples use `03 00 20`. The decoder dispatch identifies method 0 as stored, 1 as compressed with model initialization, 2 as compressed with model continuation when available, and 3 as a directory.

The archive ends when the next filename begins with NUL. Filesystem bytes can remain after that marker: the random-data test has 303 trailing bytes after BOA overwrites an unsuccessful compressed stream with a shorter stored stream. The original decoder accepts it. The reconstructed parser reports the trailing count instead of misidentifying it as another member. This was first observed on a byte-exact round-tripped archive and is consistent with the encoder's seek/overwrite fallback; it is not a proposed archive repair.

A filename of five bytes gives 34 bytes of total framing for the simple one-member examples, including the final terminator. The payload starts at offset 33, not 34. Other filenames, optional parameters, attributes and trailing bytes change that accounting. Optional nondefault parameters are recognized from code but have not been exercised with multimedia samples.

## Algorithm observations

The outer decoder is more than a per-character context predictor. At 0x95f0 it switches away from symbol decoding when the repeated-byte counter reaches 21, and has another branch copying from a previous buffer position when a separate counter exceeds 32. Both use the adaptive length decoder at 0xa65c, with lengths of 256 treated specially. The meaning and lifecycle of the latter counter still need tracing before calling it an exact match-length threshold.

The symbol decoder at 0x8e30 computes context scores from fields at offsets 0x24, 0x28 and 0x2a, weighted by context index plus eight, then can select a shorter context before trying to code a symbol. It also has special handling for contexts whose field at 0x26 equals one, exclusion tracking, escape fallback, and model updates. These are credible places to compare with PPMZ, but field semantics and equivalence to PPMZ's methods are not established.

The arithmetic decoder keeps a 16-bit code and a range initialized to 65,536. Its target is `((code + 1) * total - 1) // range`. It subtracts the selected lower interval, then shifts bits in while interval width is at most 32,768. Valid totals are at most 16,384. EOF behavior was retained for machine equivalence; a complete decoder still needs input bounds, output length and CRC checks.

## Initial work plan (steps 1–3 are now implemented)

1. Trace context allocation, symbol counts, exclusions, escape estimation and update/rescale rules; assign verified field names.
2. Translate the length model and buffer-copy/run branches with differential tests.
3. Combine these with the arithmetic primitives into a decoder that reproduces BOA's compressed members, first on small fixtures, then all Calgary files.
4. Reconstruct the encoder and test exact archive/payload reproduction before experimenting with changed modelling.
5. Evaluate useful changes on Wikipedia data and then enwik9. An arithmetic-core match is not evidence of competitive compression.

## Evidence and reproducibility

Ghidra 11.4.2 analysed the isolated COFF image using `x86:LE:32:default:gcc`. `ghidra-scripts/ExportBoa.java` exports pseudocode, function sizes and string references. The saved Ghidra project is under `evidence/ghidra-project`, with logs in `evidence/ghidra.log`; the current tool installation is temporary under `/tmp/boa-tools`. Reimport `evidence/boa.coff` and run ExportBoa.java to recreate exports with a compatible Ghidra/JDK installation.

Graph project `boa-recovered` was indexed at 2026-11-30T23:03:43Z. The cited files passed task-directed coverage checks with no recorded gaps. Two unrelated exported files had parse gaps (`000134d0.c`, lines 425 and 503; `000185d0.c`, line 69); no claims here depend on those ranges. Ghidra exports and graph coverage do not prove decompilation correctness. The arithmetic oracle and container observations supply the stronger evidence described above.
