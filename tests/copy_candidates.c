/* Exercise wrapping and hash collisions without a multi-megabyte codec run. */
#define main boa_cli_main
#include "../native/boa.c"
#undef main
#include <assert.h>
int main(void)
{
    CopyMixer m = {0};
    uint8_t ring[64] = {0}, original[1000];
    uint32_t tables[3][256] = {{0}};
    m.history = ring; m.history_mask = 63; m.table_mask = 255;
    for (unsigned e = 0; e < 3; ++e) m.positions[e] = tables[e];
    unsigned hits = 0;
    for (unsigned p = 0; p < sizeof(original); ++p) {
        original[p] = p % 23;
        int predictions[3];
        copy_candidates(&m, p, predictions);
        for (unsigned e = 0; e < 3; ++e) if (predictions[e] >= 0) {
            assert(predictions[e] == original[p]); ++hits;
        }
        ring[p & 63] = original[p];
    }
    assert(hits > 100);
    puts("Copy candidate wraparound and collision checks passed");
}
