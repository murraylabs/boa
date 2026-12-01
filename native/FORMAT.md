# BOA memory formats

Both formats store the same member records and use online BOA prediction.
All integer fields on disk are little-endian. Host pointers are never stored.
Neither format embeds pretrained model weights.

| Header offset | Legacy (0.58b) | Extended (experimental v2) |
| --- | --- | --- |
| 0–3 | `42 4f 41 00` (`BOA\0`) | same |
| 4 | `3a` | `3b` |
| 5 | solid flag | solid flag, 0 or 1 |
| 6 | one-byte memory setting, 1–15 MiB | four-byte memory budget, 16–8192 MiB |
| First member | offset 7 | offset 10 |

The extended version is deliberately rejected by original BOA and v1 readers.
The new reader accepts both versions. `-m1` through `-m15` emit legacy headers;
`-m16` and higher emit extended headers. Updates retain the archive's memory
setting and format. Member sizes and complete archives remain limited to less
than 2 GiB; a 64-bit process does not silently change that format constraint.

## Deterministic model sizing

Let `B = memory_MiB * 1048576 - 500000`. The history capacity is
`H = floor(B / 48)` rounded down to a multiple of 16, then doubled if `B > 7000000`.
The predecessor table has `H` 32-bit entries; history storage has `H + 265` bytes
including an eight-byte prefix. The sliding step is `H / 2`.

Legacy context capacity is `floor((B - 5*H) / 68) - 1`, with three times as many
symbol nodes. The 68-byte logical cost is the original 44-byte context plus
three 8-byte symbols. Preserve these counts on every ABI for compatibility.

For extended archives, first compute `C0 = floor((B - 5*H) / 112) - 1`.
Choose `K`, the smallest power of two at least `ceil(C0 / 8)`, with a minimum
of 16384 buckets. Final context capacity is
`floor((B - 5*H - 8*(K-16384)) / 112) - 1`, with three times as many symbols.
The larger context hash table prevents long lookup chains at large budgets;
legacy archives always use 16384 buckets. Charge eight bytes per bucket on
both ABIs so allocation choices cannot change the stream. The fixed 112-byte cost covers a 64-byte context and three 16-byte
symbols on x86-64. Use these SAME counts on i686, even though its pointers need
less space. The reserved 500000 bytes cover fixed tables and allocation overhead.
Pools allocate virtual capacity once and initialize nodes as needed; retained
nodes and eviction order do not depend on addresses or allocator placement.

The model budget excludes input file mappings, I/O buffers and other process
memory. For the 1 GB enwik9 input, an 8 GiB model leaves some headroom below the
Hutter 10 GB total-RAM limit, but peak RSS must still be measured on the final
configuration. The cap is not a promise of contest eligibility or compression
improvement. A 32-bit build rejects budgets above 1024 MiB.

## Deliberate order −1 escape rejection

An escape from the uniform order −1 context is rejected. The original decoder
consumed a one-wide arithmetic interval, reset exclusions and continued without
emitting a byte; this encoder never emits that branch. We retain the explicit
error so an exhausted/corrupt stream cannot keep taking non-output escapes.
This is a known decoding difference from the original, covered by a constructed
escape-stream regression; compatibility claims do not include such streams.
