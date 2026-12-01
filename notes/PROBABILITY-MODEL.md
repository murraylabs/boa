# Reconstructed BOA probability model and complete decoder

The decoder now works from reconstructed C source. It decodes all 14 Calgary files exactly and passes the broader archive tests below. No original BOA instructions are executed, and neither BOA.EXE nor DOSBox is needed at decode time.

## What BOA is doing

The recovered finite-context model uses **orders up to five**, plus byte-alphabet fallback, with a separate longer-match mechanism. This follows from the history masks in the original data and the maximum context index in model updates. It is not the same order set as the recovered PPMZ reference (8, 5, 4, 3, 2, 1, 0).

The implementation combines:

* **Context choice before coding:** each candidate gets a score derived from its maximum symbol frequency, total frequency and escape statistic, weighted by the context index plus eight. A further diversity test can favour a shorter context. The code is in `boa_decode_symbol`.
* **Special singleton prediction:** contexts with one distinct symbol use dedicated adaptive estimates for symbol versus escape, in `boa_singleton_weights`.
* **Adaptive escape estimates for larger contexts:** `boa_escape_weight` and `boa_update_escape_tables` consult and train several statistics tables. These estimates are part of the bitstream model and must match exactly.
* **Exclusion:** symbols ruled out at higher contexts are marked with the current position, so shorter contexts do not assign them probability again on that escape chain.
* **Frequency scaling and aging:** ordinary symbol weights are multiplied by eight for arithmetic coding. Counts are incremented, and are rescaled when their weighted total reaches about 14,000 or an individual count reaches 255. Zero counts are removed during ordinary rescaling; solid-boundary rescaling retains at least one.
* **Match bias:** the expected next byte of a sufficiently long previous match receives increased probability, subject to a frequency cap. A later branch copies a coded number of bytes directly from history.
* **Run-length coding:** after 21 repeated decoded bytes, a separate adaptive length model can emit a run. Match-copy lengths and repeated-byte lengths have distinct length statistics.
* **Bounded memory:** context records and symbol records have separate free lists. Least-recently-used contexts are evicted when allocation runs out, returning their symbols to the free list. The history buffer slides and rebases position references.
* **Solid continuation:** method 2 can keep the model across members, with boundary rescaling. Method 1 resets it. Each compressed member initializes a new arithmetic stream.

This is a reconstruction of observed code and behavior, not a claim that any individual technique is unique to BOA or responsible for its benchmark advantage. The next experiments can now change one mechanism at a time once a matching encoder is available.

## Source map

| Component | Source |
|---|---|
| Archive CLI and staged extraction | `src/boa_decode.py` |
| Container framing and metadata | `src/boa_format.py` |
| Native I/O, arithmetic decoder and CRC/length checks | `native/decoder.c` |
| Context, escape, match, run and transform algorithms | `native/model_generated.c` |
| Verified field sizes/offsets | `native/model_layout.h` |
| Original-address to descriptive-name mapping | `native/function-map.json` |

A context occupies 44 bytes and a symbol record eight bytes. Context fields at offsets 0x24, 0x26, 0x28 and 0x2a are respectively total symbol frequency, distinct symbol count, escape statistic and maximum symbol frequency. The state retains original address-based views to preserve 32-bit layout and allow direct comparison with the recovered code. This should be refactored gradually, with byte-exact regression tests, rather than changing the layout and probability rules together.

## Validation completed

`tests/native_archives.py` passed **54 archives / 60 members / 4,264,720 decoded bytes**, with exact comparison to the source files and CRC checks. The fixtures cover:

* all 14 Calgary files;
* flexible and solid multi-file archives;
* memory settings 1, 2, 4, 7 and 15 MB, including a 180,000-byte low-memory pressure input;
* empty and tiny inputs, history-buffer boundaries, repeated alphabets and long runs;
* methods 0, 1, 2 and 3 (stored, reset-compressed, continuation-compressed and directory);
* WAV, BMP and 669 preprocessing, and an explicit combined delta/interleave case;
* nested paths and an empty directory;
* BOA's trailing bytes after unsuccessful-compression fallback.

The explicit empty-directory member and combined preprocessing fixture were constructed from BOA-produced archives and then independently decoded by the original BOA executable. They are identified as derived fixtures in `results/format-edge-fixtures.json`. The other archives were produced directly by BOA. All native outputs in the final suite are compared to the original input bytes, not just their CRCs.

`tests/native_errors.py` also checks CRC failure, truncated input, unsafe paths and refusal to overwrite an existing output directory. Failed verification does not publish an extraction directory. This is bounded validation, not a proof covering every malformed archive.

The earlier arithmetic oracle still records 18,000 interval updates against the original x86 arithmetic routines. Whole-archive tests now exercise the connected probability model and preprocessing as well.

## Scope and next steps

The decoder targets BOA **0.58b** and currently requires a 32-bit x86 Linux/libc environment. It is a working research decoder, not a hardened general-purpose archive utility or a portable library. DOS attributes are parsed but not restored on Linux. It is not an enwik9 benchmark or a prize submission.

The **encoder remains unreconstructed**. Next work is to reconstruct that side and reproduce payloads exactly, then test changes to context scoring, escape estimation and match handling on Wikipedia samples. Decompression compatibility by itself does not improve compression ratio.

## Provenance

The model was rebuilt from Ghidra-exported C, recovered per-function global types, the original initialized data tables and manually reconstructed runtime/arithmetic functions. The normal build consumes only C source and headers. `scripts/generate_native.py` is a separate regeneration tool, not a runtime dependency. Graph project `boa-native-model` indexes the reconstructed source; `boa-recovered` remains the original pseudocode reference. No vendor-derived code has been assigned a new license or published.
