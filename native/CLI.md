# BOA v1 command compatibility

Build from `boa-research` with `make -C native`. Use `native/boa` for the full
interface. Encoding, decoding and archive management run entirely in C.
Settings 1–15 retain the original BOA 0.58b format and model counts.
Settings 16–8192 use the extended format in [FORMAT.md](FORMAT.md).

```sh
# Create or update an ordinary archive; original-style flags.
native/boa -a -m15 example.b58 file1.txt file2.txt

# Recursive solid archive, retaining specified paths. Quote wildcards so BOA
# can apply DOS-style matching and recurse with the original search pattern.
native/boa -s -r -ps -X'data/private/*' example-solid.b58 'data/*.*'

native/boa -v example.b58
native/boa -t example.b58
native/boa -x example.b58 --output extracted
native/boa -e example.b58 --output flattened
native/boa -d example.b58 'old/*'
```

`encode`/`add`, `decode`/`extract`, `extract-flat`, `list`, `test` and `delete`
are aliases for the original `-a`, `-x`, `-e`, `-v`, `-t` and `-d` commands.
Omitting the command means add/update. An archive name without an extension
gets `.b58`. `--` ends option parsing. `-m 15` is also accepted.

| Flag | Implemented behavior |
| --- | --- |
| `-a` | Create, append or replace files in a flexible archive |
| `-x` | Extract with stored paths; optional member patterns |
| `-e` | Extract selected files using basenames only |
| `-v` | List sizes, methods, CRCs, names and archive mode |
| `-d` | Delete matching members from a flexible archive |
| `-t` | Decode and verify CRCs; also accepts member patterns |
| `-s` | Write solid members sharing the model across files |
| `-r` | Search subdirectories recursively, including exact filename patterns |
| `-p0` | Store basenames only |
| `-pr` | Store recursively discovered paths (the default) |
| `-ps` | Store specified and recursively discovered relative paths |
| `-Xpattern` | Exclude a specified input path/pattern; repeatable |
| `-S` | Include hidden/system inputs |
| `-m1` … `-m8192` | Select model budget in MiB; default 15; i686 maximum 1024 |

For example, searching `DIR/*.*` recursively stores `A.TXT` and `SUB/B.TXT`
with `-pr`, `DIR/A.TXT` and `DIR/SUB/B.TXT` with `-ps`, or just the basenames
with `-p0`. The original executable was used to establish these behaviors.
`-XDIR/SUB/B.TXT` excludes that path; `-XB.TXT` does not exclude every nested
file named B.TXT. Member-selection patterns match stored paths, not arbitrary
basenames. Matching is ASCII-case-insensitive; `*.*` also matches extensionless
files. The host shell still controls unquoted wildcard expansion.

## Archive and extraction integrity

Edits validate the original archive's payload CRCs first. New/replaced members
are encoded into a temporary sibling file; untouched records are copied byte
for byte, including their original headers and compressed payloads. A complete,
flushed file replaces the original by rename. Concurrent editors using this
implementation take an advisory lock; identity/size/mtime are checked again
before replacement. Solid archives cannot be updated or deleted from, matching
the original format restriction. Edits retain the archive's memory setting;
an explicitly conflicting `-m` setting is rejected.

Extraction decodes into a private staging directory before publishing files.
Unselected solid members are still decoded to maintain the model state. Every
member is CRC-checked, even when only a subset is selected. Existing files,
symlinks, unsafe paths, and flattened-name collisions are rejected. Publication
uses no-clobber hard links in the destination filesystem, with rollback of newly
created paths on ordinary errors. Existing directories may be reused. Filesystems
must support hard links; the tested Linux and mounted Windows workspace do.

`--output DIR` is optional: without it, extraction uses the current directory,
as the original command does. The destination can be new or an existing directory.
No overwrite prompt is implemented; move conflicting files aside explicitly.

## Platform differences and remaining scope

- Builds target x86-64 Linux by default; `make -C native ARCH=32` builds i686.
  Both use typed host pointers and identical fixed-width model arithmetic.
  Python is only for research/tests.
- Disk path lookup follows the host's case sensitivity. Stored pattern matching
  is ASCII-case-insensitive; we do not emulate every DOS locale/wildcard quirk.
- UTF-8 filenames are converted to CP437 with a 256-byte on-disk limit.
  Unrepresentable names and DOS-special characters are rejected.
- `-S` includes POSIX dotfiles and files/directories with hidden/system bits in
  `user.DOSATTRIB`. Extraction preserves DOS bits in that xattr where supported
  and maps the readonly bit to POSIX write permissions. This is not a Windows
  native-attribute API or an emulation of every DOS filesystem.
- Source symlinks are not followed. Explicit directory arguments can also be
  scanned; empty directories are not newly archived. Existing directory records
  are decoded and preserved by archive edits.
- Solid output uses method 1 followed by method 2 and always emits compressed
  payloads, including empty members. Ordinary output may store expanded payloads.
  This is valid BOA input, not a promise of identical bytes to the original's
  file-ordering, mode-selection, or compression heuristics.
- Automatic WAV/BMP/669 preprocessing remains unimplemented in the encoder.
  Those files can be encoded without transforms, and the decoder supports the
  original transforms. `--force-compress` is an additional testing option.
- Files and complete archives must be smaller than 2 GiB in this reconstruction.
- The older `boa-encoder` and `boa-decoder` remain compatibility tools for the
  initial test harnesses. Their smaller interfaces have not gained all manager
  flags; use the combined `boa` executable for the commands described here.

## Reproduce validation

```sh
make -C native test          # native decoding and unified dispatch regression
make -C native test-encoder  # original decoder versus C encoder, Calgary etc.
make -C native test-parity   # bidirectional commands, edits, paths and solid data
```

The optional tests use the archived original `BOA.EXE` under the local DOSBox
runtime. They compare extracted bytes, parsed stored paths, and untouched raw
member records. They do not equate matching console text with correct output.

`results/archive-parity.json` records the original executable hash, retained
artifact directory, bidirectional cases and additional failure checks.
`results/original-cli-probes.json` records the initial behavior probes.
The earlier 33-archive encoder compatibility suite and 88-archive decoder suite
remain separately recorded. These tests demonstrate the covered behaviors;
they are not a claim that every possible DOS command/environment is identical.

The completed archive-feature run passed 11 bidirectional fixture groups plus
an additional bidirectional exact-filename recursion case, cross-editing,
selection and failure checks. The unified parser/extractor independently passed
**88 archives / 96 members** byte-for-byte (`results/unified-decodes.json`).
Solid cases cover 1, 2, 7 and 15 MiB, empty members, incompressible bytes,
long matches and memory pressure. Hidden/system attribute mapping was tested
on POSIX; DOS console formatting and all Windows filesystem behaviors are not
claimed identical.
