# C encoder

Build and run from `boa-research`:

```sh
make -C native
native/boa encode -m15 example.b58 input.txt
native/boa test example.b58
```

The combined `boa` command creates and updates flexible archives, and writes
solid archives with `-s`. See [CLI compatibility](CLI.md) for all commands, path
modes, exclusions, platform differences and edit/extraction guarantees.

`-m` selects 1–15 MiB of model memory and defaults to 15. Inputs are memory-mapped,
so this setting is not a total process RAM limit. Files and archives must be
smaller than 2 GiB. Ordinary members reset the model and use stored fallback if
compression would expand the payload. Solid members retain/rescale the model
and always emit compressed data. `--force-compress` disables ordinary fallback.

The encoder writes BOA headers, CRC32, timestamps and DOS attributes. UTF-8
filenames are converted to CP437. It does not automatically preprocess multimedia
files; arbitrary bytes can still be encoded without transforms. Compatible
output is not necessarily byte-identical to the original compressor's output.

## Reading the implementation

- `boa.c`: unified command-line parsing and operation dispatch.
- `file_selection.h`: recursion, path modes, exclusions and attributes.
- `archive_index.h`, `archive_extract.h`, `archive_edit.h`: listing, staged
  extraction and copy-on-write edits.
- `encoder.c`: input mapping, archive framing and stored fallback.
- `range_encoder.h`: the 16-bit arithmetic encoder and delayed carry bits.
- `encode_model.h`: context selection, symbol/escape intervals, adaptive length
  coding, run/match decisions, and history-window sliding.
- `model_state.h`: descriptive names for the recovered model's state addresses.
- `codec_runtime.c`: shared allocation, CRC, I/O and recovered-model integration.
- `model_generated.c`: existing decompiler-derived context tables, eviction,
  adaptive escape estimates and model updates, shared by encoder and decoder.

The new encoder logic is handwritten with named fields and small functions.
The shared recovered model retains its original address-based representation;
it has not been rewritten into a portable library. The executables currently
require 32-bit x86 Linux and libc32. Python is not a build or runtime dependency.

The important invariant is that encoder and decoder update the same model after
choosing an interval. Runs and long matches skip symbol-by-symbol updates, so
they must also reproduce the decoder's generation counters, exclusions and
history hashes. The encoder limits copying to the current history window and
input size, and handles overlapping matches using already-known input bytes.

## Compatibility tests

```sh
make -C native test-encoder
```

The optional Python harness compiles no code; it drives the C executables and
the archived original `BOA.EXE` under the locally supplied DOSBox runtime. It
compares every extracted byte with its source after both decoders have run.
Fixtures cover all 14 Calgary files, empty/tiny streams, run and history-window
boundaries, all byte values, random data, memory pressure, long matches, mixed
runs, stored fallback and multiple archive members. `--force-compress` ensures
that difficult small/random fixtures really exercise the probability model.

The completed suite passed **33 archives / 35 members** through both decoders.
The broader native-decoder regression suite also passed **88 archives / 96
members** after sharing the runtime.

Results go to `results/encoder-compat.json`; each run retains its C-produced
archives, original decoder logs and extracted files under `work/encoder-*`.
The original executable's SHA-256 is recorded in the report. A native round trip
alone is insufficient evidence because encoder and decoder share model code.

The expanded bidirectional archive-feature suite is documented in [CLI.md](CLI.md).
