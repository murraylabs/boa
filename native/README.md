# Reconstructed BOA 0.58b decoder

This is a working source-level reconstruction of BOA's decoder, including its probability model. It does not launch the original executable or emulate its instructions. The model compiles to native x86-64 (default) or i686 Linux code and uses standard libc. The C program also parses the container, verifies CRCs and stages extraction. Neither building nor normal use requires Python.

From the `boa-research` directory:

```sh
make -C native
native/boa test path/to/archive.b58
native/boa decode path/to/archive.b58 --output new-directory
```

The combined command accepts a new or existing output directory and refuses to overwrite files. Files are staged until the archive has decoded and passed CRC verification. Paths are validated and timestamps restored; DOS attributes are mapped where the host supports them (see CLI.md). Trailing bytes left by BOA's store-fallback behavior are reported and ignored as the original decoder does.

Supported codec behavior includes stored members, compressed members, solid continuation, directories, exclusion, adaptive escapes, context selection and eviction, count rescaling, match copying, run lengths, and inverse delta/interleave preprocessing. This targets **version 0.58b**, not hypothetical later BOA formats. A compatible C encoder is available; see [encoder usage](ENCODER.md) for supported writer modes and original-decoder compatibility tests.

## Build and source

A normal 64-bit GCC/libc development environment builds the default executable
on a fresh checkout. Subsequent bare `make` and `make test` calls retain the last
selected architecture in an ignored `.build-config` stamp. Compiler/flag changes
update that stamp and rebuild; an unchanged build does not recompile.
Use `make -C native ARCH=32` for i686 (requires GCC multilib and libc32).
Both ABIs use the same probability model and produce identical archive bytes
for the same inputs, settings and metadata.

`portable_model.c` contains typed context/symbol lists, adaptive escape tables,
history matching, CRC and decoding. `model_state.h` declares adaptive state;
`model_layout.h` declares host-pointer structures. No fixed-address mappings or
pointer-to-int conversions are needed. Probability counters remain explicitly
32-bit. The historical `model_generated.c`, `model_prototypes.h` and
`initial_data.h` are retained as forensic references and are not compiled.

`archive_header.h` defines legacy and extended-memory framing. `archive.c`,
`archive_index.h`, `archive_extract.h` and `archive_edit.h` implement the archive
operations; `codec_runtime.c` supplies shared I/O and range decoding.

Normal builds use these C sources directly. They do **not** need BOA.EXE, Ghidra, Unicorn, the DOS emulator, or the recovered pseudocode. `scripts/generate_native.py` is the separate forensic regeneration step: it reads the original recovered artifacts and type metadata and overwrites generated source files. Do not run it after hand-editing those files without preserving the changes.

## Validation

```sh
make -C native test
```

This extracts available original-BOA fixtures and compares every decoded byte to its source, covering Calgary, solid members, small inputs, long runs, low-memory pressure, and multimedia preprocessing. The completed suite passed **88 archives / 96 members**, including all 14 Calgary files. The standalone C CLI is tested in both extraction and verification modes; results are written to `results/native-cli.json`. Python remains an optional research/test harness and legacy frontend, not a runtime or build dependency. Original executable addresses and names are mapped in `function-map.json`.

The code remains a research reconstruction; the portable model retains BOA’s original prediction and adaptation rules. It has not been evaluated on every possible archive or adversarial corruption, and it is not a Hutter Prize submission. Preserve the original provenance; no new license is assigned to reverse-engineered vendor-derived material here.

## Unified command and original flags

Use `boa` for the complete interface: `-a`, `-x`, `-e`, `-v`, `-d`, `-t`,
`-s`, `-r`, `-p0`, `-pr`, `-ps`, `-X`, `-S` and `-m1` through `-m8192` (up to `-m1024` on i686).
See [CLI compatibility and tests](CLI.md) for behavior, examples and platform
differences. `boa --help` lists the commands. Existing helper binaries retain
their earlier interfaces for the regression harnesses.

## Larger models

`make -C native ARCH=64` followed by `native/boa -a -m256 sample.b58 input.txt`
selects a 256 MiB model budget. The default remains 15. Settings 1–15 preserve
legacy model counts and the 0.58b format; larger settings use the experimental
0x3b format documented in [FORMAT.md](FORMAT.md). Only updated decoders can read
these extended archives. There are no pretrained weights: each independent
member learns from its bytes, and solid members share that adaptive state.

The maximum is 8192 MiB (8 GiB). This is a model allocation budget, not total
process RSS. Input mappings and I/O need additional memory. Extended budgets use
fixed logical 64-bit node costs even on i686, making the stream ABI-independent.
At legacy settings, native 64-bit pointers increase actual model RAM compared
with the original program; preserving context counts preserves compatibility.

## Experimental copy mixture

`boa --experimental-copy` selects a separate single-file research format with
copy, context and number experts with learned confidence and a learned-weight
mixer over them. See [EXPERIMENTAL.md](EXPERIMENTAL.md)
for commands, memory accounting, model differences and benchmark methodology.
