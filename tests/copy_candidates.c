/* Exercise copy-expert wrapping, hash collisions, substitution and shift
 * tolerance, the number experts, the wide range coder and the mixer without
 * a multi-megabyte codec run. */
#define main boa_cli_main
#include "../native/boa.c"
#undef main
#include <assert.h>

static unsigned check_copy_experts(bool second, bool realign, bool far, bool drops)
{
    CopyMixer m = {0};
    uint8_t ring[64] = {0}, original[1000];
    static uint32_t tables[2 * COPY_LENGTHS][256];
    memset(tables, 0, sizeof(tables));
    m.history = ring; m.history_mask = 63; m.table_mask = 255;
    m.lengths[0] = 4; m.lengths[1] = 8;
    m.realign = realign;
    m.far = far;
    for (unsigned t = 0; t < COPY_LENGTHS; ++t) {
        m.newest[t] = tables[t];
        if (second) m.older[t] = tables[COPY_LENGTHS + t];
    }
    for (unsigned e = 0; e < COPY_EXPERTS; ++e) m.experts[e].pointer = m.experts[e].lost = -1;
    unsigned hits = 0, misses = 0;
    for (unsigned p = 0; p < sizeof(original); ++p) {
        /* Period 23, with one substituted byte every 97 positions and,
         * optionally, a byte dropped from the pattern every 211. */
        original[p] = p % 97 == 96 ? 200 : (p + (drops ? p / 211 : 0)) % 23;
        int predictions[COPY_EXPERTS];
        copy_predict_all(&m, p, predictions);
        for (unsigned e = 0; e < COPY_EXPERTS; ++e) {
            if (predictions[e] >= 0) {
                /* A held source must stay inside the 64-byte ring. */
                assert(m.experts[e].pointer < (int64_t)p && (int64_t)p - m.experts[e].pointer <= 64);
                if (predictions[e] == original[p]) ++hits; else ++misses;
            } else assert(second || e >= COPY_LENGTHS || m.experts[e].pointer < 0);
            copy_advance(&m.experts[e], predictions[e] == original[p], m.realign, m.far);
        }
        ring[p & 63] = original[p];
    }
    /* Nearly every prediction is right; the disturbances are the misses. */
    assert(hits > 1500 && misses < hits / (drops ? 10 : 20));
    return hits;
}

/* A number computed from earlier numbers is learned and then predicted. */
static void check_number_experts(void)
{
    NumberExperts *n = calloc(1, sizeof(*n));
    assert(n);
    n->slots = calloc((size_t)1 << NUMBER_SLOT_BITS, sizeof(NumberSlot));
    assert(n->slots);
    unsigned right = 0, lattice = 0;
    for (unsigned round = 0; round < 40; ++round) {
        char line[160];
        unsigned people = 1200 + round * 137, area = 31 + round * 3, count = 17 + round * 29 % people;
        /* density = people / area to one decimal; share = count / people as a percentage. */
        unsigned density = (people * 100 + area / 2) / area;
        unsigned share = (count * 10000 + people / 2) / people;
        int length = snprintf(line, sizeof(line), "pop %u,%03u in %u.0 km gives %u.%u per km, with %u.%02u%% old.\n",
                              people / 1000, people % 1000, area, density / 10, density % 10, share / 100, share % 100);
        for (int i = 0; i < length; ++i) {
            number_prepare(n);
            int expected = number_expected(n);
            unsigned feasible = number_feasible_digits(n);
            if (round >= 20) {
                if (expected == (unsigned char)line[i] && line[i] >= '0' && line[i] <= '9') ++right;
                if (feasible) { assert(feasible >> (line[i] - '0') & 1); ++lattice; }
            }
            number_update(n, (unsigned char)line[i]);
        }
    }
    /* The density digits are predicted, and the percentage stays on its grid. */
    assert(right >= 40 && lattice >= 20);
    free(n->slots);
    free(n);
}

static void check_wide_coder(void)
{
    /* Skewed, tiny and huge totals must round trip symbol for symbol. */
    FILE *file = tmpfile();
    assert(file);
    enum { COUNT = 20000 };
    static uint64_t lows[COUNT], widths[COUNT], totals[COUNT];
    uint64_t state = 58;
    WideCoder encoder = {.file = file, .range = UINT64_MAX};
    for (unsigned i = 0; i < COUNT; ++i) {
        state = state * UINT64_C(6364136223846793005) + UINT64_C(1442695040888963407);
        totals[i] = i % 3 == 0 ? 2 + (state >> 60) : (UINT64_C(1) << 32) + (state >> 40);
        widths[i] = i % 7 == 0 ? 1 : 1 + (state >> 33) % totals[i];
        lows[i] = (state >> 11) % (totals[i] - widths[i] + 1);
        wide_encode(&encoder, lows[i], widths[i], totals[i]);
    }
    wide_finish(&encoder);
    long size = ftell(file);
    rewind(file);
    WideCoder decoder = {.file = file, .remaining = (uint64_t)size};
    wide_start_decoding(&decoder);
    for (unsigned i = 0; i < COUNT; ++i) {
        uint64_t target = wide_target(&decoder, totals[i]);
        assert(target >= lows[i] && target < lows[i] + widths[i]);
        wide_consume(&decoder, lows[i], widths[i]);
    }
    fclose(file);
}

/* The mixer's tables, its count tables, and that it learns: with BOA and the
 * experts silent, a repeating text must become nearly free once a count table
 * keyed by the previous two bytes has seen it. */
static void check_mixer(void)
{
    Mixer *x = model_calloc(1, sizeof(*x));
    mix_initialize(x, true);
    assert(mix_log(1) == 0 && mix_log(2) == 256 && mix_log(3) == 406 && mix_log(UINT64_C(1) << 40) == 40 * 256);
    /* Log-odds are quantised to 1/256 bit, about 40 probability steps here. */
    assert(mix_squash(0) >= 32748 && mix_squash(0) <= 32788);
    assert(mix_squash(256) >= 43670 && mix_squash(256) <= 43710);   /* two to one: 2/3 */
    assert(mix_squash(-MIX_LIMIT) == 1 && mix_squash(MIX_LIMIT) >= 65534);
    for (int d = -MIX_LIMIT; d < MIX_LIMIT; ++d) {
        unsigned p = mix_squash(d);
        assert(p <= mix_squash(d + 1));
        if (d > -2000 && d < 2000) assert(abs(mix_log(p) - mix_log(65536 - p) - d) <= 2);
    }
    for (uint64_t v = 1; v < 100000; ++v) assert(mix_log(v) <= mix_log(v + 1));

    CountTable *t = &x->tables[0];
    count_load(t, 0x12345678);
    assert(t->used == 0);
    for (const char *c = "aabcdaeaaaaaaaaaaaaaaa"; *c; ++c) {
        count_update(t, (unsigned char)*c);
        count_load(t, 0x12345678);
        assert(t->used >= 1 && t->used <= 4);
        for (unsigned k = 0; k < t->used; ++k) assert(t->counts[k] >= 1 && t->counts[k] <= 15);
    }
    assert(t->used == 4);
    unsigned best = 0;
    bool kept = false;
    for (unsigned k = 0; k < 4; ++k) {
        if (t->counts[k] > t->counts[best]) best = k;
        if (t->symbols[k] == 'e') kept = true;
    }
    assert(t->symbols[best] == 'a' && kept);
    count_load(t, 0x12345400);   /* same slot, different check: starts empty */
    assert(t->used == 0);
    count_update(t, 'z');
    count_load(t, 0x12345678);
    assert(t->used == 0);

    static const char text[] = "the quick brown fox jumps over a lazy dog. ";
    uint64_t flat[256], early = 0, late = 0;
    unsigned previous = 0;
    for (unsigned b = 0; b < 256; ++b) flat[b] = x->masses[1][256 + b] = UINT64_C(1) << 24;
    for (unsigned e = 0; e < MIX_NAMERS; ++e) mix_name(x, e, -1, NULL);
    for (unsigned i = 0; i < 40000; ++i) {
        unsigned value = (unsigned char)text[i % (sizeof(text) - 1)], node = 1;
        count_load(t, research_hash(previous & 0xFFFF, 9));
        mix_prepare(x, flat, -1);
        for (unsigned bit = 8; bit--;) {
            unsigned sets[MIX_SELECTORS] = {node, bit, bit, bit};
            unsigned p = mix_predict(x, node, bit, sets, bit), one = value >> bit & 1;
            assert(p >= 1 && p <= 65535);
            uint64_t cost = (uint64_t)(16 * 256 - mix_log(one ? p : 65536 - p));
            if (i < 40) early += cost; else if (i >= 30000) late += cost;
            mix_learn(x, one);
            node = node * 2 + one;
        }
        count_update(t, value);
        previous = previous << 8 | value;
    }
    /* Costs are in 1/256 bit per byte. Two bytes always determine the next
     * one here, so the cost must fall from about eight bits to almost nothing. */
    assert(early / 40 > 6 * 256 && late / 10000 < 26);
}

int main(void)
{
    unsigned plain = check_copy_experts(false, false, false, false);
    /* Second candidates add predictions; realignment recovers dropped bytes sooner. */
    assert(check_copy_experts(true, false, false, false) > plain);
    assert(check_copy_experts(false, true, false, true) > check_copy_experts(false, false, false, true));
    assert(check_copy_experts(true, true, true, true) > plain);
    check_number_experts();
    check_wide_coder();
    check_mixer();
    puts("Copy expert, number expert, wide range coder and mixer checks passed");
}
