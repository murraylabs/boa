/* Experimental byte-wise BOA mixture. This format is deliberately separate
 * from BOA archives. All probabilities and updates use integer arithmetic. */
#define COPY_SCALE 16384u
#define COPY_EXPERTS 3

typedef struct {
    uint8_t *history;
    uint32_t *positions[COPY_EXPERTS];
    size_t history_mask, table_mask;
    uint32_t weights[COPY_EXPERTS + 1];
} CopyMixer;

/* Flatten BOA's escape cascade into a byte distribution. We preserve its
 * context ordering and update decisions, but remove the impossible final
 * escape and quantize to a positive frequency for every byte. This is NOT
 * the legacy run/match-length coder; comparisons need a no-copy ablation. */
static unsigned copy_base_distribution(int order, uint32_t frequencies[256],
                                       int owners[256], int *first)
{
    uint64_t mass[256] = {0}, remaining = UINT64_C(1) << 32;
    bool excluded[256] = {false};
    unsigned scores[6] = {0};
    boa_prepare_contexts(order);
    for (int i = 1; i <= order; ++i) {
        BoaContext *c = active_contexts[i];
        unsigned total = 8 * (c->total_frequency + c->escape_weight);
        if (total) scores[i] = ((c->maximum_frequency << 11) / total) * (i + 8);
    }
    int selected = order;
    *first = -2;
    while (selected >= -1) {
        for (int candidate = selected - 1; candidate > 0; --candidate) {
            BoaContext *c = active_contexts[selected];
            bool diverse = c->distinct_symbols > 4 &&
                c->total_frequency * 4 <= c->distinct_symbols * 5;
            if (scores[selected] < scores[candidate] || diverse) selected = candidate;
        }
        if (*first == -2) *first = selected;
        BoaContext *c = active_contexts[selected];
        unsigned weights[256] = {0}, total = 0, escape = 0;
        if (c->distinct_symbols == 1) {
            BoaSymbol *s = c->symbols;
            if (!excluded[s->symbol]) {
                int e;
                boa_singleton_weights(c, s->frequency, &total, &e);
                weights[s->symbol] = total;
                escape = e;
            }
        } else {
            for (BoaSymbol *s = c->symbols; s; s = s->next)
                if (!excluded[s->symbol]) total += weights[s->symbol] = symbol_weight(c, s);
            if (total && selected >= 0) escape = boa_escape_weight(c);
        }
        if (total) {
            for (unsigned b = 0; b < 256; ++b) if (weights[b]) {
                mass[b] = remaining * weights[b] / (total + escape);
                owners[b] = selected;
                excluded[b] = true;
            }
            remaining = remaining * escape / (total + escape);
        }
        --selected;
    }
    uint64_t sum = 0;
    for (unsigned b = 0; b < 256; ++b) sum += mass[b];
    if (!sum) die("empty experimental probability model");
    unsigned total = 0;
    for (unsigned b = 0; b < 256; ++b)
        total += frequencies[b] = 1 + mass[b] * (COPY_SCALE - 256) / sum;
    return total;
}

static size_t copy_power_of_two(size_t limit)
{
    size_t result = 1;
    while (result <= limit / 2) result *= 2;
    return result;
}

static void copy_initialize(CopyMixer *m, unsigned memory)
{
    /* Share the requested budget, rather than adding the index on top of BOA.
     * Require >=32 MiB so the reduced BOA budget uses bounded extended pools. */
    if (memory < 32) die("experimental memory must be 32..8192 MiB");
    unsigned reserve = memory / 8;
    initialize_model(memory - reserve);
    size_t bytes = (size_t)reserve * 1048576;
    size_t history = copy_power_of_two(bytes / 2);
    size_t slots = copy_power_of_two((bytes - history) / (COPY_EXPERTS * sizeof(uint32_t)));
    m->history = model_calloc(history, 1);
    m->history_mask = history - 1;
    m->table_mask = slots - 1;
    for (unsigned e = 0; e < COPY_EXPERTS; ++e)
        m->positions[e] = model_calloc(slots, sizeof(uint32_t));
    for (unsigned e = 0; e <= COPY_EXPERTS; ++e) m->weights[e] = 16384;
    boa_model_reset();
}

static void copy_candidates(CopyMixer *m, unsigned position, int prediction[3])
{
    static const unsigned lengths[3] = {4, 8, 16};
    for (unsigned e = 0; e < COPY_EXPERTS; ++e) {
        prediction[e] = -1;
        unsigned length = lengths[e];
        if (position < length) continue;
        uint32_t hash = 2166136261u;
        for (unsigned j = length; j; --j)
            hash = (hash ^ m->history[(position - j) & m->history_mask]) * 16777619u;
        uint32_t *slot = &m->positions[e][hash & m->table_mask];
        unsigned source = *slot;
        /* Source points at the predicted byte, not the end of its context.
         * Zero is a sentinel; valid sources are at least length. */
        if (source >= length && source < position &&
            (uint64_t)position - source + length <= m->history_mask + 1) {
            bool equal = true;
            for (unsigned j = 1; j <= length; ++j)
                if (m->history[(source - j) & m->history_mask] !=
                    m->history[(position - j) & m->history_mask]) equal = false;
            if (equal) prediction[e] = m->history[source & m->history_mask];
        }
        *slot = position;
    }
}

/* A copy expert puts 15/16 probability on its prediction and retains 1/16
 * of the BOA distribution. Inactive experts use BOA unchanged. */
static unsigned copy_probability(unsigned base, int prediction, unsigned byte)
{
    if (prediction < 0) return base;
    return base / 16 + (prediction == (int)byte ? COPY_SCALE * 15 / 16 : 0);
}

static unsigned copy_mix(CopyMixer *m, const uint32_t base[256], unsigned base_total,
                         const int prediction[3], uint32_t mixed[256])
{
    unsigned total = 0;
    for (unsigned b = 0; b < 256; ++b) {
        unsigned p = (uint64_t)base[b] * COPY_SCALE / base_total;
        uint64_t sum = (uint64_t)m->weights[0] * p;
        for (unsigned e = 0; e < COPY_EXPERTS; ++e)
            sum += (uint64_t)m->weights[e + 1] * copy_probability(p, prediction[e], b);
        /* Floors leave room for a one-count safety floor on all symbols. */
        mixed[b] = 1 + (sum * (COPY_SCALE - 256) / 65536 / COPY_SCALE);
        total += mixed[b];
    }
    return total;
}

static void copy_learn(CopyMixer *m, unsigned base, unsigned base_total,
                       const int prediction[3], unsigned byte)
{
    uint64_t likelihood[4], total = 0;
    unsigned p = (uint64_t)base * COPY_SCALE / base_total;
    likelihood[0] = (uint64_t)m->weights[0] * p;
    total += likelihood[0];
    for (unsigned e = 0; e < COPY_EXPERTS; ++e) {
        likelihood[e + 1] = (uint64_t)m->weights[e + 1] * copy_probability(p, prediction[e], byte);
        total += likelihood[e + 1];
    }
    unsigned sum = 0;
    /* Bayesian update with 1/64 fixed sharing: experts can recover after a
     * bad stretch. The small rounding remainder goes to the BOA expert. */
    for (unsigned e = 0; e < 4; ++e)
        sum += m->weights[e] = 256 + likelihood[e] * 64512 / total;
    m->weights[0] += 65536 - sum;
}

static uint32_t copy_read_u32(FILE *file)
{
    uint8_t b[4];
    if (fread(b, 1, 4, file) != 4) die("truncated experimental header");
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

/* Deliberately narrow interface: one file, no metadata, solid members or edits.
 * Format BXM1: magic, total budget MiB, output size, CRC32, copy-enabled flag,
 * payload size (all u32 LE), then the range-coded payload. */
static int copy_main(int argc, char **argv)
{
    if (argc != 7 || (strcmp(argv[2], "encode") && strcmp(argv[2], "decode")))
        die("usage: boa --experimental-copy encode|decode MEMORY INPUT OUTPUT on|off");
    bool encode = !strcmp(argv[2], "encode");
    unsigned memory = parse_model_memory(argv[3]);
    bool enabled = !strcmp(argv[6], "on");
    if (!enabled && strcmp(argv[6], "off")) die("copy switch must be on or off");
    FILE *source = fopen(argv[4], "rb");
    if (!source) die("cannot open experimental input");
    struct stat metadata;
    if (fstat(fileno(source), &metadata) || !S_ISREG(metadata.st_mode) ||
        metadata.st_size < 0 || metadata.st_size > INT_MAX) die("experimental input must be below 2 GiB");
    unsigned size = metadata.st_size, expected_crc = 0;
    if (!encode) {
        char magic[4];
        if (fread(magic, 1, 4, source) != 4 || memcmp(magic, "BXM1", 4)) die("not a BXM1 stream");
        if (copy_read_u32(source) != memory) die("experimental budget mismatch");
        size = copy_read_u32(source);
        expected_crc = copy_read_u32(source);
        if (copy_read_u32(source) != enabled) die("experimental mode mismatch");
        unsigned packed = copy_read_u32(source);
        if (size > INT_MAX || metadata.st_size < 24 || packed != metadata.st_size - 24 || packed < 2)
            die("invalid experimental stream length");
        input_file = source;
        input_remaining = packed;
        boa_range_init();
    }
    CopyMixer mixer = {0};
    copy_initialize(&mixer, memory);
    FILE *output = fopen(argv[5], "wbx");
    if (!output) die("experimental destination must not exist");
    unfinished_archive = argv[5];
    atexit(remove_unfinished_archive);
    if (encode) {
        write_bytes(output, "BXM1", 4);
        write_u32(output, memory); write_u32(output, size);
        write_u32(output, 0); write_u32(output, enabled); write_u32(output, 0);
    }
    BoaRangeEncoder coder = {.output = output, .width = 65536};
    int order = 0;
    uint32_t crc = boa_crc_start();
    for (unsigned position = 0; position < size; ++position) {
        uint32_t base[256], mixed[256];
        int owners[256], first, predictions[3] = {-1, -1, -1};
        unsigned base_total = copy_base_distribution(order, base, owners, &first);
        if (enabled) copy_candidates(&mixer, position, predictions);
        unsigned total = copy_mix(&mixer, base, base_total, predictions, mixed);
        int value = encode ? fgetc(source) : 0;
        if (value == EOF) die("experimental input read failed");
        unsigned low = 0;
        if (encode) {
            for (int b = 0; b < value; ++b) low += mixed[b];
            range_encode(&coder, low, low + mixed[value], total);
        } else {
            unsigned target = boa_range_target(total);
            while (value < 255 && low + mixed[value] <= target) low += mixed[value++];
            boa_range_update(low, low + mixed[value], total);
            if (fputc(value, output) == EOF) die("experimental output error");
        }
        if (enabled) copy_learn(&mixer, base[value], base_total, predictions, value);
        uint8_t byte = value;
        crc = boa_crc_update(crc, &byte, 1);
        mixer.history[position & mixer.history_mask] = byte;
        boa_update_escape_tables(active_contexts[first], first, owners[value] == first);
        history_bytes[history_position] = byte;
        order = boa_model_update(order, owners[value], byte);
        if (history_position == history_capacity) slide_history();
    }
    crc = boa_crc_finish(crc);
    if (encode) {
        range_finish(&coder);
        long end = ftell(output);
        if (end < 24 || end > INT_MAX || fseek(output, 12, SEEK_SET)) die("experimental output too large");
        write_u32(output, crc);
        if (fseek(output, 20, SEEK_SET)) die("experimental seek failed");
        write_u32(output, end - 24);
    } else if (crc != expected_crc) die("experimental CRC mismatch");
    if (ferror(source) || fclose(source) || fclose(output)) die("experimental I/O error");
    unfinished_archive = NULL;
    return 0;
}
