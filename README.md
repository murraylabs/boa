# BOA resurrection lab

This lab now contains a working reconstructed **BOA 0.58b decoder**, including its probability model. It is intended for investigating BOA ideas toward a possible Hutter Prize attempt. The combined C `boa` command now supports encoding, decoding, listing, recursive
selection, solid archives and flexible-archive updates/deletion; see [CLI
compatibility](native/CLI.md). A compatible C encoder shares that model; see [encoder usage and limitations](native/ENCODER.md). This is not a prize-ready compressor.

Start with [native decoder usage](native/README.md):

```sh
make -C native
native/boa encode -m15 results/example.b58 corpus/calgary/book2
native/boa test work/calgary_book2/A.B58
native/boa decode work/calgary_book2/A.B58 --output results/book2-decoded
```

The standalone decoder, including archive parsing and extraction, builds and runs without Python. It compiles from C source and runs without the original BOA executable, DOSBox, Ghidra or Unicorn. The current build defaults to x86-64 Linux; `make -C native ARCH=32` builds i686.
Model settings above 15 MiB use a new, versioned format; see [native/FORMAT.md](native/FORMAT.md).

## Reproduce

From this directory, on the current Linux host:

```sh
python3 scripts/setup.py
python3 scripts/inspect_boa.py
python3 scripts/inspect_archives.py
python3 scripts/make_probes.py
python3 scripts/benchmark.py --suite calgary
python3 scripts/benchmark.py --suite probes --timeout 180
```

Python uses only its standard library. DOSBox and its extra shared libraries are extracted locally under `vendor/runtime`; nothing was installed system-wide. The Ubuntu noble packages used are dosbox, libsdl1.2debian, libsdl-net1.2, libsdl-sound1.2 and libmikmod3. Package archives are retained in downloads. The remaining shared libraries come from the host; this runtime bundle is not universally portable.

The original distributions are retained intact. `scripts/fetch.py` checks hashes against `evidence/downloads.json`. Those hashes pin the bytes retrieved here; they are not independently authenticated author signatures. Calgary is the 14-file version (3,141,622 bytes). Vendor PPMZ source is separate from the executable: this lab has not rebuilt it or demonstrated binary/source equivalence.

The harness uses fresh DOS working directories, fixed input filename and timestamp, BOA `-m15` flexible archives, and the distributed PPMZ DOS executable with its default settings. Both outputs must decode byte-for-byte to the source before a paired result is accepted. Complete archive sizes, input/output hashes and logs are retained. DOSBox status alone is not treated as success. Failures/timeouts are recorded explicitly. Timings include emulator startup and both codecs' encoding/decoding; they are **not** native performance measurements. Runs of the same suite overwrite that suite's results/work directories; copy them before changing settings.

## What we actually know

* BOA 0.58b is a 32-bit DJGPP DOS program with a 2,048-byte DOS stub and an appended i386 COFF image. Its COFF symbol count is zero. `evidence/boa-layout.json` records the sections.
* The four files in the recovered BOA archive are BOA.EXE, README.TXT, CWSDPMI.EXE and CWSDPMI.DOC. No source is included in this distribution; this does not establish whether source survives elsewhere.
* Sutton's README credits Charles Bloom's PPMZ with providing a few ideas. That is narrower evidence than a claim that BOA is a PPMZ derivative. It also mentions custom WAV, BMP and 669 modes and solid archiving. These are potential confounders for algorithm comparisons.
* The recovered PPMZ source identifies itself as 9.1. Its `PPM_Write_LOE` in `vendor/ppmz/ppmcoder.c:946` first tries the deterministic predictor, then scores contexts of orders 8, 5, 4, 3, 2, 1 and 0, selects a starting order, and falls back while maintaining exclusions and updating skipped contexts. This is a reference mechanism, not evidence BOA implements the same mechanism.
* Source discovery used graph project `boa-ppmz-reference`, indexed 2026-11-30T22:50:14Z. Coverage checked for ppmcoder.c and version.c: no recorded issues, best effort only.

## Investigation sequence

1. Reproduce all 14 independent Calgary round trips; keep container bytes distinct from payload sizes printed by the binaries. Compare PPMZ coder choices explicitly before claiming a best-settings win.
2. Rank BOA's advantage by bytes and by bits per input byte. Investigate the biggest text advantage first; separate image/binary special modes.
3. Reduce that input while preserving a measured gap. Keep equal-length controls and test context length, frequency, recency, escape diversity, and memory pressure separately. The initial probes are exploratory stimuli, not isolated causal tests.
4. Recover BOA's archive framing and arithmetic decoder, then trace predictor updates. The stripped COFF layout is the entry point for disassembly. Do not attribute a measured size difference to context selection without further evidence.
5. Build an independently documented experimental codec with a matching decoder; test every change on held-out text and multiple seeds. Carry useful mechanisms into a modern baseline, measuring full package cost.
6. Progress from small Wikipedia samples to enwik8 for development and finally the exact enwik9 file. A Calgary win is not evidence of Hutter competitiveness.

## Prize constraints and rights

The [official detailed rules](https://www.hutter1.net/prize/hrules.htm), saved on 2026-11-30, target exactly 1,000,000,000 bytes of enwik9 and charge for the programs as well as the archive. They specify a runtime bound of 70,000/T hours, at most 10GB RAM and 100GB temporary disk, no GPU, and no outside input. Alternative packaging has its own size formula. An award needs at least 1% improvement over the applicable record, and documented source under an OSI-approved license. Check the live rules and accepted record before any submission; old headline record numbers are not a target.

BOA's README permits free distribution only with all original files and no charge; it is not an open-source license. PPMZ's README refers to the Bloom Public License; the linked license endpoint returned 404. Treat the recovered code/binaries as reference materials, preserve their notices, and resolve source licensing before incorporating vendor code into a submission. This lab neither republishes them nor assigns them a new license.

Sources: [SAC listing](https://www.sac.sk/files.php?d=7&l=B), [Bloom's PPMZ page](https://cbloom.com/src/ppmz.html), [Calgary reference](https://www.mattmahoney.net/dc/calgary.html). Exact download URLs, dates and hashes are in the manifest.

Initial probe runs used a 30-second limit and produced timeouts; their ledger is retained as `results/probes-initial-30s.jsonl`. Emulator settings changed from automatic maximum cycles to fixed 200,000 dynamic cycles during the initial Calgary run, so even emulator elapsed times are not directly comparable across that run. Subsequent harness runs record the configuration hash.

Preliminary archive-field reconstruction is in `evidence/FORMAT-NOTES.txt`; validated cases are in `evidence/archive-fields.json`. `results/SUMMARY.txt` is generated by `python3 scripts/report.py`.

## First measured results

All 14 Calgary files passed paired BOA/PPMZ round trips. BOA's independent archives total 751,524 bytes versus PPMZ's 760,468 (8,944 bytes saved). The biggest absolute gains were geo (2,809) and pic (2,768); among book1/book2/news, book2 led at 1,059 bytes. Three files favoured PPMZ. This is not a reproduction of a solid-archive benchmark.

A bounded prefix reduction of book2 retained a 25-byte BOA lead at 32,768 input bytes (10,126 versus 10,151). At 16,384 bytes the sign reversed (5,845 versus 5,836). The positive case is saved in `results/reduced.bin`; the search is not a minimality proof. Reproduce with:

```sh
python3 scripts/reduce_case.py corpus/calgary/book2 --prefix 65536
```

Native comparisons, all 14 files round-trip verified, are in `results/MODERN-COMPARISON.txt`: 7-Zip PPMd order 8 / 64MiB 747,290; BOA -m15 751,524; bzip2 -9 828,347; xz -9e 843,828; Zstandard -19 882,030; gzip -9 1,017,547 bytes. Containers are counted, executables are not. These settings are not equal-memory or equal-speed comparisons. Commands and native versions are recorded; run `scripts/modern.py` and `scripts/ppmd.py` to repeat.

The [Large Text Compression Benchmark](https://www.mattmahoney.net/dc/text.html), updated 2026-11-29 and consulted 2026-11-30, already reports BOA -m15 on enwik9: 213,845,481 compressed bytes and 213,901,294 including its zipped decompressor. Leading listed packages are approximately 89–97 MB, with varying memory/time limits and verification status. These are externally reported results, not local reproductions, and benchmark rank is not proof of Hutter eligibility. The historical compressor is a mechanism-research starting point, not a competitive submission as it stands.

## Direct reverse engineering

See `notes/REVERSE-ENGINEERING.md` for the reconstructed container reader, stored-member decoder, and arithmetic primitives. The arithmetic code matches the original x86 routines across 18,000 tested interval updates. Ghidra pseudocode and its project are preserved. The probability model has since been reconstructed in `native/model_generated.c`; the complete decoder and its validation are documented in `native/README.md` and `notes/PROBABILITY-MODEL.md`.

The extended synthetic runs completed: seven paired round trips, with the alphabet and repeated-phrase cases exceeding the 180-second limit. These timeouts do not establish codec defects. See `results/probes.jsonl`.

## CI and release preparation

`.github/workflows/linux.yml` builds Linux/i686 and x86-64 on Ubuntu 24.04, verifies
checksum-pinned original BOA/Calgary inputs, and runs both-direction compatibility
and CLI tests, plus cross-ABI extended-memory and sanitizer checks.
The manual **Publish Linux release** action rebuilds and tests the selected `main`
commit, then packages its x86-64 executable, matching C sources and checksums.
Publication is Linux x86-64 only; i686 remains a compatibility test target.
Only `gurumeditati0n` can initiate or rerun publication, and only from `main`.
To publish, choose Actions → Publish Linux release → Run workflow, select `main`,
and enter a new version. Approve the pending `release` environment deployment
with that same account. The environment permits only the `main` branch, requires
that reviewer, and disables administrator approval bypass. Repository admins
can still change these policies. Tag pushes and ordinary CI never publish.
Existing tags must point to the tested commit; published assets are never replaced.
Tags containing a hyphen are marked prereleases. See `RELEASE.txt` and
`PROVENANCE.txt` for runtime requirements, supported platforms and source provenance.

To reproduce the CI setup on an Ubuntu x86_64 host, install `gcc-multilib`,
`libc6-dev-i386`, `dosbox` and `python3`, then run:

```sh
make -C native ARCH=64
python3 scripts/prepare_ci.py
make -C native ARCH=64 test-parity test-encoder test
python3 scripts/package_release.py --version v0.2.0-rc.1
```

Linux is currently the only native build target. Windows and modern macOS need
source-level ports; neither is advertised as supported by this release workflow.
