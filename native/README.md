# Reconstructed BOA 0.58b decoder

This is a working source-level reconstruction of BOA's decoder, including its probability model. It does not launch the original executable or emulate its instructions. The model compiles to native 32-bit x86 Linux code and uses standard libc. The C program also parses the container, verifies CRCs and stages extraction. Neither building nor normal use requires Python.

From the `boa-research` directory:

```sh
make -C native
native/boa test path/to/archive.b58
native/boa decode path/to/archive.b58 --output new-directory
```

The combined command accepts a new or existing output directory and refuses to overwrite files. Files are staged until the archive has decoded and passed CRC verification. Paths are validated and timestamps restored; DOS attributes are mapped where the host supports them (see CLI.md). Trailing bytes left by BOA's store-fallback behavior are reported and ignored as the original decoder does.

Supported codec behavior includes stored members, compressed members, solid continuation, directories, exclusion, adaptive escapes, context selection and eviction, count rescaling, match copying, run lengths, and inverse delta/interleave preprocessing. This targets **version 0.58b**, not hypothetical later BOA formats. A compatible C encoder is available; see [encoder usage](ENCODER.md) for supported writer modes and original-decoder compatibility tests.

## Build and source

A 32-bit GCC/libc development environment is required. On this workspace, the missing multilib development files were extracted locally under `toolchain/`; runtime libc32 was already present. Nothing was installed system-wide. On a normally configured Linux host, GCC multilib and libc6-dev-i386 supply these dependencies. The build script supports either configuration. The resulting binary still needs the platform's 32-bit libc runtime.

`archive.c` provides native container parsing, CP437 filename conversion, path checks, staged extraction and timestamp restoration. `decoder.c` dispatches decoding and checks member lengths/CRCs; `codec_runtime.c` supplies the shared model runtime and arithmetic decoding primitives. `model_generated.c` contains the reconstructed context/escape/match/length algorithms with descriptive function names. `model_layout.h` documents the 44-byte context and 8-byte symbol layouts. `initial_data.h` contains constant data tables; it contains no executable machine-code implementation. The address names retained in global-state accesses preserve the recovered memory layout and make comparison with the disassembly possible. State occupies a private, non-executable mapping in the decoder process.

Normal builds use these C sources directly. They do **not** need BOA.EXE, Ghidra, Unicorn, the DOS emulator, or the recovered pseudocode. `scripts/generate_native.py` is the separate forensic regeneration step: it reads the original recovered artifacts and type metadata and overwrites generated source files. Do not run it after hand-editing those files without preserving the changes.

## Validation

```sh
make -C native test
```

This extracts available original-BOA fixtures and compares every decoded byte to its source, covering Calgary, solid members, small inputs, long runs, low-memory pressure, and multimedia preprocessing. The completed suite passed **54 archives / 60 members**, including all 14 Calgary files. The standalone C CLI is tested in both extraction and verification modes; results are written to `results/native-cli.json`. Python remains an optional research/test harness and legacy frontend, not a runtime or build dependency. Original executable addresses and names are mapped in `function-map.json`.

The code remains a research reconstruction with an intentionally faithful 32-bit layout, rather than a cleaned-up portable compression library. It has not been evaluated on every possible archive or adversarial corruption, and it is not a Hutter Prize submission. Preserve the original provenance; no new license is assigned to reverse-engineered vendor-derived material here.

## Unified command and original flags

Use `boa` for the complete interface: `-a`, `-x`, `-e`, `-v`, `-d`, `-t`,
`-s`, `-r`, `-p0`, `-pr`, `-ps`, `-X`, `-S` and `-m1` through `-m15`.
See [CLI compatibility and tests](CLI.md) for behavior, examples and platform
differences. `boa --help` lists the commands. Existing helper binaries retain
their earlier interfaces for the regression harnesses.
