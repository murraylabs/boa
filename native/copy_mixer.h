/* Experimental byte-wise BOA mixture (format BXM2). Deliberately separate from
 * BOA archives. All probabilities and updates use integer arithmetic, so the
 * encoder and decoder reproduce each other exactly on any host. */
#define COPY_LENGTHS 2
#define COPY_EXPERTS 4        /* per context length: the occurrence before the newest, then the newest */
#define COPY_RUN_LEVELS 12
#define COPY_MISS_LEVELS 4    /* 0, 1, 2+ recent misses; 3 = just realigned */
#define COPY_BASE_LEVELS 8
#define COPY_COUNT_LIMIT 16384u
#define COPY_PRIOR 4u
#define COPY_REALIGN_KEY 4    /* bytes that must agree to accept a shifted source */
#define COPY_REALIGN_REACH 16 /* how far either way a shifted source is searched for */
#define COPY_LOST_LIMIT 32    /* bytes a dropped source is still tracked for realignment */
#define COPY_FAR_KEY 6        /* "far": bytes that must agree beyond the near reach */
#define COPY_FAR_REACH 256    /* "far": how far ahead a dropped source may resume */
#define COPY_FAR_LIMIT 250    /* "far": bytes a dropped source is tracked */

/* How often a prediction has been right in one situation. */
typedef struct { uint16_t hits, seen; } CopyBucket;

/* One copy expert follows a single earlier position ("pointer") for as long
 * as it keeps predicting well. It is found by looking up the last few bytes,
 * and survives isolated mismatches as substitutions. */
typedef struct {
    int64_t pointer;       /* position whose byte is predicted next; -1 when idle */
    int64_t lost;          /* where a dropped source would be now; -1 when none */
    uint32_t run;          /* correct predictions since the last miss or acquisition */
    uint16_t misses;       /* last 16 outcomes, newest in bit 0; 1 = miss */
    uint8_t lost_age;
    bool realigned;        /* pointer came from a shift and has not yet proved itself */
    CopyBucket buckets[COPY_MISS_LEVELS][COPY_RUN_LEVELS][COPY_BASE_LEVELS];
} CopyExpert;

typedef struct {
    uint8_t *history;      /* circular copy of the decoded bytes */
    size_t history_mask, table_mask;
    unsigned lengths[COPY_LENGTHS];
    uint32_t *newest[COPY_LENGTHS];  /* hash of `length` bytes -> position that followed them */
    uint32_t *older[COPY_LENGTHS];   /* the position before that; NULL unless "multi" */
    bool realign, far;
    CopyExpert experts[COPY_EXPERTS];  /* [t] older and [COPY_LENGTHS + t] newest for length t */
} CopyMixer;

/* ---- 64-bit carryless range coder -------------------------------------
 * BOA's 16-bit coder caps totals at 16384, which forces a 1/16384 floor on
 * every byte value. Totals here are about 2^32, so the floor is negligible. */
#define WIDE_TOP (UINT64_C(1) << 56)
#define WIDE_BOTTOM (UINT64_C(1) << 48)
typedef struct {
    FILE *file;
    uint64_t low, range, code;
    uint64_t remaining;    /* decoder: payload bytes not yet read */
} WideCoder;

static bool wide_must_shift(WideCoder *coder)
{
    if ((coder->low ^ (coder->low + coder->range)) < WIDE_TOP) return true;
    if (coder->range >= WIDE_BOTTOM) return false;
    /* Too narrow but straddling a byte boundary: end the interval at it. */
    coder->range = (0 - coder->low) & (WIDE_BOTTOM - 1);
    return true;
}
static void wide_encode(WideCoder *coder, uint64_t low, uint64_t width, uint64_t total)
{
    coder->range /= total;
    coder->low += low * coder->range;
    coder->range *= width;
    while (wide_must_shift(coder)) {
        if (fputc((int)(coder->low >> 56), coder->file) == EOF) die("experimental output error");
        coder->low <<= 8;
        coder->range <<= 8;
    }
}
static void wide_finish(WideCoder *coder)
{
    for (unsigned i = 0; i < 8; ++i) {
        if (fputc((int)(coder->low >> 56), coder->file) == EOF) die("experimental output error");
        coder->low <<= 8;
    }
}
static uint64_t wide_next_byte(WideCoder *coder)
{
    if (!coder->remaining) return 0;
    --coder->remaining;
    int byte = fgetc(coder->file);
    if (byte == EOF) die("truncated experimental stream");
    return (uint64_t)byte;
}
static void wide_start_decoding(WideCoder *coder)
{
    coder->low = 0;
    coder->range = UINT64_MAX;
    for (unsigned i = 0; i < 8; ++i) coder->code = coder->code << 8 | wide_next_byte(coder);
}
static uint64_t wide_target(WideCoder *coder, uint64_t total)
{
    coder->range /= total;
    uint64_t target = (coder->code - coder->low) / coder->range;
    if (target >= total) die("corrupt experimental stream");
    return target;
}
static void wide_consume(WideCoder *coder, uint64_t low, uint64_t width)
{
    coder->low += low * coder->range;
    coder->range *= width;
    while (wide_must_shift(coder)) {
        coder->code = coder->code << 8 | wide_next_byte(coder);
        coder->low <<= 8;
        coder->range <<= 8;
    }
}

/* ---- BOA's model as one distribution over all 256 bytes ----------------
 * Escape probabilities are multiplied down the backoff chain. Context order,
 * exclusions and weights are BOA's own; the impossible final escape is
 * removed. Masses are fractions of 2^32, floored at one. Returns their sum. */
static uint64_t copy_base_distribution(int order, uint64_t mass[256], int8_t owners[256], int *first)
{
    /* Work at 2^48 so one division per context level keeps enough precision;
     * the result is reduced to 2^32 at the end. */
    uint64_t remaining = UINT64_C(1) << 48;
    bool excluded[256] = {false};
    unsigned scores[6] = {0};
    memset(mass, 0, 256 * sizeof(*mass));
    memset(owners, -1, 256);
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
        uint64_t total = 0, escape = 0;
        if (c->distinct_symbols == 1) {
            BoaSymbol *s = c->symbols;
            if (!excluded[s->symbol]) {
                unsigned hit;
                int miss;
                boa_singleton_weights(c, s->frequency, &hit, &miss);
                total = hit;
                escape = (uint64_t)miss;
                uint64_t unit = remaining / (total + escape);
                mass[s->symbol] = unit * total;
                owners[s->symbol] = (int8_t)selected;
                excluded[s->symbol] = true;
                remaining = unit * escape;
            }
        } else {
            for (BoaSymbol *s = c->symbols; s; s = s->next)
                if (!excluded[s->symbol]) total += symbol_weight(c, s);
            if (total) {
                if (selected >= 0) escape = boa_escape_weight(c);
                uint64_t unit = remaining / (total + escape);
                for (BoaSymbol *s = c->symbols; s; s = s->next) {
                    if (excluded[s->symbol]) continue;
                    mass[s->symbol] = unit * symbol_weight(c, s);
                    owners[s->symbol] = (int8_t)selected;
                    excluded[s->symbol] = true;
                }
                remaining = unit * escape;
            }
        }
        --selected;
    }
    uint64_t sum = 0;
    for (unsigned b = 0; b < 256; ++b) {
        mass[b] >>= 16;
        if (!mass[b]) mass[b] = 1;
        sum += mass[b];
    }
    return sum;
}

/* ---- copy experts ------------------------------------------------------ */
static size_t copy_power_of_two(size_t limit)
{
    size_t result = 1;
    while (result <= limit / 2) result *= 2;
    return result;
}

static void copy_initialize(CopyMixer *m, unsigned memory, bool multi, bool realign, bool far)
{
    /* Share the requested budget, rather than adding the index on top of BOA.
     * A quarter goes to the copy history and tables, so an 8 GiB budget keeps
     * 1 GiB of history. Require >=32 MiB so the reduced BOA budget still uses
     * the bounded extended pools. */
    static const unsigned lengths[COPY_LENGTHS] = {8, 20};
    if (memory < 32) die("experimental memory must be 32..8192 MiB");
    unsigned reserve = memory / 4;
    initialize_model(memory - reserve);
    size_t bytes = (size_t)reserve * 1048576;
    size_t history = copy_power_of_two(bytes / 2);
    size_t slots = copy_power_of_two((bytes - history) / (COPY_LENGTHS * sizeof(uint32_t)));
    m->history = model_calloc(history, 1);
    m->history_mask = history - 1;
    m->table_mask = slots - 1;
    m->realign = realign;
    m->far = far;
    for (unsigned t = 0; t < COPY_LENGTHS; ++t) {
        m->lengths[t] = lengths[t];
        m->newest[t] = model_calloc(slots, sizeof(uint32_t));
        /* Screening only: the second-candidate tables are not in the budget. */
        if (multi) m->older[t] = model_calloc(slots, sizeof(uint32_t));
    }
    for (unsigned e = 0; e < COPY_EXPERTS; ++e) m->experts[e].pointer = m->experts[e].lost = -1;
    boa_model_reset();
}

/* `source` if it followed the same `length` bytes as `position` and both still
 * lie inside the circular history; otherwise -1. Zero is the empty sentinel. */
static int64_t copy_verified(const CopyMixer *m, unsigned length, uint32_t source, unsigned position)
{
    if (source < length || source >= position ||
        (uint64_t)position - source + length > m->history_mask + 1) return -1;
    for (unsigned j = 1; j <= length; ++j)
        if (m->history[(source - j) & m->history_mask] != m->history[(position - j) & m->history_mask])
            return -1;
    return source;
}

/* The newest earlier position that followed the same bytes, and the one
 * before it when second candidates are kept. Records the current position. */
static void copy_lookup(CopyMixer *m, unsigned table, unsigned position, int64_t sources[2])
{
    unsigned length = m->lengths[table];
    sources[0] = sources[1] = -1;
    if (position < length) return;
    uint32_t hash = 2166136261u;
    for (unsigned j = length; j; --j)
        hash = (hash ^ m->history[(position - j) & m->history_mask]) * 16777619u;
    size_t slot = (hash ^ hash >> 15) & m->table_mask;
    uint32_t newest = m->newest[table][slot];
    sources[0] = copy_verified(m, length, newest, position);
    if (m->older[table]) {
        sources[1] = copy_verified(m, length, m->older[table][slot], position);
        m->older[table][slot] = newest;
    }
    m->newest[table][slot] = position;
}

/* After an inserted or deleted stretch the source is still right but shifted.
 * Look a few bytes either side of where it is (or was, if just dropped) for a
 * place whose preceding bytes equal the bytes just decoded. */
static bool copy_resumes(const CopyMixer *m, int64_t candidate, unsigned position, unsigned key)
{
    if (candidate < (int64_t)key || candidate >= (int64_t)position || position < key ||
        (uint64_t)position - (uint64_t)candidate + key > m->history_mask + 1) return false;
    for (unsigned j = 1; j <= key; ++j)
        if (m->history[((size_t)candidate - j) & m->history_mask] != m->history[(position - j) & m->history_mask])
            return false;
    return true;
}
static void copy_realign(CopyMixer *m, CopyExpert *x, unsigned position)
{
    bool held = x->pointer >= 0;
    int64_t anchor = held ? x->pointer : x->lost, found = -1;
    if (anchor < 0) return;
    if (held && __builtin_popcount(x->misses & 0xf) < 2) return;
    for (int step = held ? 1 : 0; step <= 2 * COPY_REALIGN_REACH && found < 0; ++step) {
        int64_t candidate = anchor + (step & 1 ? (step + 1) / 2 : -(step / 2));
        if (copy_resumes(m, candidate, position, COPY_REALIGN_KEY)) found = candidate;
    }
    /* "far": a dropped source may resume well past a variable stretch (the
     * template continues after a different name), or back where it was when
     * the new text has had extra bytes. A longer key keeps this honest. */
    if (found < 0 && m->far && !held) {
        int64_t back = (int64_t)x->lost_age + COPY_REALIGN_REACH;
        for (int64_t shift = COPY_REALIGN_REACH + 1; shift <= COPY_FAR_REACH && found < 0; ++shift) {
            if (copy_resumes(m, anchor + shift, position, COPY_FAR_KEY)) found = anchor + shift;
            else if (shift <= back && copy_resumes(m, anchor - shift, position, COPY_FAR_KEY)) found = anchor - shift;
        }
    }
    if (found < 0) return;
    x->pointer = found;
    x->lost = -1;
    x->run = 0;
    x->misses = 1;
    x->realigned = true;
}

/* The byte this expert expects next, or -1. Uses decoded history only. */
static int copy_predict(CopyMixer *m, CopyExpert *x, unsigned position, int64_t fresh)
{
    /* Take a freshly verified source when idle, or when the held one has
     * missed recently and the lookup points somewhere else. */
    if (fresh >= 0 && (x->pointer < 0 || ((x->misses & 0xff) && fresh != x->pointer))) {
        x->pointer = fresh;
        x->lost = -1;
        x->run = 0;
        x->misses = 0;
        x->realigned = false;
    } else if (m->realign) copy_realign(m, x, position);
    return x->pointer < 0 ? -1 : m->history[(size_t)x->pointer & m->history_mask];
}

static void copy_predict_all(CopyMixer *m, unsigned position, int predictions[COPY_EXPERTS])
{
    for (unsigned t = 0; t < COPY_LENGTHS; ++t) {
        int64_t sources[2];
        copy_lookup(m, t, position, sources);
        predictions[t] = copy_predict(m, &m->experts[t], position, sources[1]);
        predictions[COPY_LENGTHS + t] = copy_predict(m, &m->experts[COPY_LENGTHS + t], position, sources[0]);
    }
}

static void copy_advance(CopyExpert *x, bool hit, bool keep_lost, bool far)
{
    if (x->pointer < 0) {
        if (x->lost >= 0) {
            ++x->lost;
            if (++x->lost_age > (far ? COPY_FAR_LIMIT : COPY_LOST_LIMIT)) x->lost = -1;
        }
        return;
    }
    /* A miss is treated as a substituted byte: keep following the source.
     * Four misses in the last eight predictions drop it. */
    ++x->pointer;
    x->misses = (uint16_t)(x->misses << 1 | !hit);
    if (hit) {
        if (++x->run >= 32) x->realigned = false;
    } else {
        x->run = 0;
        x->realigned = false;
        if (__builtin_popcount(x->misses & 0xff) >= 4) {
            if (keep_lost) { x->lost = x->pointer; x->lost_age = 0; }
            x->pointer = -1;
        }
    }
}

static unsigned copy_base_level(uint64_t before, uint64_t total);
/* Situation of a prediction: recent misses, length of the current run and
 * how much the base model already believes in the predicted byte. */
static CopyBucket *copy_bucket(CopyExpert *x, uint64_t before, uint64_t total)
{
    unsigned misses = (unsigned)__builtin_popcount(x->misses);
    unsigned run = 0;
    for (uint32_t r = x->run; r && run < COPY_RUN_LEVELS - 1; r >>= 1) ++run;
    unsigned base = copy_base_level(before, total);
    return &x->buckets[x->realigned ? 3 : misses > 2 ? 2 : misses][run][base];
}

/* Replace the predicted byte's mass with the hit rate observed in this
 * situation (starting from the base model's own estimate), and rescale every
 * other byte in proportion. Returns the new total. */
static uint64_t copy_apply(const CopyBucket *bucket, uint64_t mass[256], uint64_t total,
                           unsigned prediction)
{
    uint64_t before = mass[prediction];
    uint64_t after = (bucket->hits * total + COPY_PRIOR * before) / (bucket->seen + COPY_PRIOR);
    if (after < 1) after = 1;
    if (after > total - 256) after = total - 256;
    /* mass * factor never exceeds (total - after) << 31, which fits 64 bits. */
    uint64_t factor = ((total - after) << 31) / (total - before);
    uint64_t sum = after;
    for (unsigned b = 0; b < 256; ++b) {
        if (b == prediction) continue;
        uint64_t scaled = mass[b] * factor >> 31;
        sum += mass[b] = scaled ? scaled : 1;
    }
    mass[prediction] = after;
    return sum;
}

/* The same for a set of bytes: the set as a whole receives its observed hit
 * rate, shared among its members in proportion to their existing masses.
 * `before` is the members' current total. */
static uint64_t copy_apply_set(const CopyBucket *bucket, uint64_t mass[256], uint64_t total,
                               const uint8_t *members, unsigned count, uint64_t before)
{
    uint64_t after = (bucket->hits * total + COPY_PRIOR * before) / (bucket->seen + COPY_PRIOR);
    if (after < count) after = count;
    if (after > total - 256) after = total - 256;
    uint64_t inside = (after << 31) / before, outside = ((total - after) << 31) / (total - before);
    uint64_t kept[16], sum = 0;
    for (unsigned i = 0; i < count; ++i) kept[i] = mass[members[i]];
    for (unsigned b = 0; b < 256; ++b) {
        uint64_t scaled = mass[b] * outside >> 31;
        mass[b] = scaled ? scaled : 1;
    }
    for (unsigned i = 0; i < count; ++i) {
        uint64_t scaled = kept[i] * inside >> 31;
        mass[members[i]] = scaled ? scaled : 1;
    }
    for (unsigned b = 0; b < 256; ++b) sum += mass[b];
    return sum;
}

static void copy_learn(CopyBucket *bucket, bool hit)
{
    if (bucket->seen >= COPY_COUNT_LIMIT) {
        bucket->seen /= 2;
        bucket->hits /= 2;
    }
    ++bucket->seen;
    bucket->hits += hit;
}

/* ---- switchable research experts ---------------------------------------
 * Each is a small table: a hashed context remembers the byte that followed it
 * last time and how many times in a row that was right. They differ only in
 * what the context is. Tables are 16 MiB each, allocated only when enabled,
 * and are NOT counted in the model budget: these are screening experiments. */
enum {
    FEATURE_COPY = 1,    /* long-range copy experts (above) */
    FEATURE_ORDER6 = 2,  /* last six bytes */
    FEATURE_SKIP = 4,    /* bytes -6..-3, ignoring the last two (variable slots) */
    FEATURE_MASK = 8,    /* last eight bytes with every digit treated alike (templates) */
    FEATURE_WORD = 16,   /* previous word + start of the current word */
    FEATURE_SSE = 32,    /* recalibrate the most likely byte given the previous byte */
    FEATURE_ORDER8 = 64,   /* last eight bytes as they are (control for FEATURE_MASK) */
    FEATURE_MULTI = 128,   /* copy: also follow the occurrence before the newest one */
    FEATURE_REALIGN = 256, /* copy: recover a source shifted by an insertion or deletion */
    FEATURE_RELATE = 512,  /* numbers computed from earlier numbers by a learned relation */
    FEATURE_LATTICE = 1024,/* percentages that must be a whole count over an earlier number */
    FEATURE_SIEVE = 2048,  /* the few bytes ever seen after a context, as a set */
    FEATURE_WORD2 = 4096,  /* two previous words + start of the current word */
    FEATURE_FAR = 8192,    /* copy: a dropped source may resume up to 256 bytes on */
    FEATURE_STEP = 16384,  /* numbers: the number here last time plus a learned step */
    FEATURE_LEAN = FEATURE_COPY | FEATURE_MULTI | FEATURE_REALIGN | FEATURE_MASK | FEATURE_WORD |
                   FEATURE_RELATE | FEATURE_LATTICE,
    FEATURE_VOTE = 32768,  /* recalibrate the most likely byte given which experts back it */
    FEATURE_ALL = 65535, /* every single-byte expert above; the mixer is separate */
    FEATURE_MIX = 65536,   /* blend chain, plain BOA and each context length with learned weights */
    FEATURE_TABLES = 131072, /* mixer: six more hashed contexts with small counts */
    FEATURE_REFINE = 262144  /* mixer: correct its probability given the previous bytes */
};
#define VOTE_EXPERTS (HASH_EXPERTS + COPY_EXPERTS + 1)
#define HASH_EXPERTS 6
#define SIEVE_EXPERTS 2
#define SIEVE_MEMBERS 3
#define HASH_BITS 22
#define HASH_STREAK_LEVELS 8
#define SSE_LEVELS 24

typedef struct {
    uint32_t *slots;     /* check:16 | byte:8 | streak:8 */
    uint32_t context;
    CopyBucket buckets[HASH_STREAK_LEVELS][COPY_BASE_LEVELS];
} HashExpert;

/* The sieve: for a context, the last few different bytes that followed it.
 * It names no byte; it says the next one is very probably among these, which
 * takes probability away from every byte the context has never produced. */
typedef struct {
    uint64_t *slots;     /* check:16 | streak:8 | count:8 | three members, newest first */
    uint32_t context;
    CopyBucket buckets[SIEVE_MEMBERS + 1][HASH_STREAK_LEVELS][COPY_BASE_LEVELS];
} SieveExpert;

typedef struct {
    unsigned features;
    HashExpert hashed[HASH_EXPERTS];
    SieveExpert sieves[SIEVE_EXPERTS];  /* digit-collapsed context; word context */
    uint64_t recent, masked;          /* last eight bytes; same with digits collapsed */
    uint32_t word, previous_word, earlier_word;
    unsigned word_length;             /* letters in the current word, at most 7 */
    uint32_t counted[6];              /* contexts of the mixer's count tables */
    unsigned previous_byte;
    CopyBucket (*sse)[SSE_LEVELS];    /* [previous byte][confidence level] */
    CopyBucket (*vote)[2][SSE_LEVELS]; /* [experts backing the byte][any expert against][confidence level] */
} ResearchExperts;

static uint32_t research_hash(uint64_t value, uint64_t salt)
{
    return (uint32_t)(((value + salt) * UINT64_C(0x9E3779B97F4A7C15)) >> 32);
}
static void research_contexts(ResearchExperts *r)
{
    r->hashed[0].context = research_hash(r->recent & UINT64_C(0xFFFFFFFFFFFF), 1);
    r->hashed[1].context = research_hash((r->recent >> 16) & 0xFFFFFFFFu, 2);
    r->hashed[2].context = research_hash(r->masked, 3);
    r->hashed[3].context = research_hash(((uint64_t)r->previous_word << 32) | r->word,
                                         4 + (r->word ? 0 : r->previous_byte));
    r->hashed[4].context = research_hash(r->recent, 261);
    r->hashed[5].context = research_hash(((uint64_t)r->previous_word << 32) | r->word,
                                         262 + r->earlier_word + (r->word ? 0 : r->previous_byte));
    /* Mixer tables: six bytes; eight with digits alike; previous word and the
     * start of this one; this word alone; two previous words; previous word
     * and three bytes. */
    r->counted[0] = research_hash(r->recent & UINT64_C(0xFFFFFFFFFFFF), 301);
    r->counted[1] = research_hash(r->masked, 302);
    r->counted[2] = research_hash(((uint64_t)r->previous_word << 32) | r->word,
                                  303 + (r->word ? 0 : r->previous_byte));
    r->counted[3] = research_hash(r->word, 560 + (r->word ? 0 : (r->recent & 0xFFFF)));
    r->counted[4] = research_hash(((uint64_t)r->previous_word << 32) | r->word,
                                  307 + r->earlier_word + (r->word ? 0 : r->previous_byte));
    r->counted[5] = research_hash(((uint64_t)r->previous_word << 32) | (r->recent & 0xFFFFFF), 308);
    r->sieves[0].context = r->hashed[2].context;
    r->sieves[1].context = r->hashed[3].context;
}
static void research_initialize(ResearchExperts *r, unsigned features)
{
    static const unsigned bits[HASH_EXPERTS] = {FEATURE_ORDER6, FEATURE_SKIP, FEATURE_MASK, FEATURE_WORD, FEATURE_ORDER8,
                                                FEATURE_WORD2};
    r->features = features;
    for (unsigned e = 0; e < HASH_EXPERTS; ++e)
        if (features & bits[e]) r->hashed[e].slots = model_calloc((size_t)1 << HASH_BITS, sizeof(uint32_t));
    if (features & FEATURE_SSE) r->sse = model_calloc(256, sizeof(*r->sse));
    if (features & FEATURE_VOTE) r->vote = model_calloc((size_t)1 << VOTE_EXPERTS, sizeof(*r->vote));
    if (features & FEATURE_SIEVE)
        for (unsigned e = 0; e < SIEVE_EXPERTS; ++e)
            r->sieves[e].slots = model_calloc((size_t)1 << HASH_BITS, sizeof(uint64_t));
    research_contexts(r);
}
static int hash_predict(const HashExpert *x, unsigned *streak)
{
    if (!x->slots) return -1;
    uint32_t slot = x->slots[x->context >> (32 - HASH_BITS)];
    if (slot >> 16 != (x->context & 0xffff)) return -1;
    *streak = slot & 255;
    return (int)(slot >> 8 & 255);
}
static void hash_update(HashExpert *x, unsigned value)
{
    if (!x->slots) return;
    uint32_t *slot = &x->slots[x->context >> (32 - HASH_BITS)], check = x->context & 0xffff;
    if (*slot >> 16 == check && (*slot >> 8 & 255) == value) {
        if ((*slot & 255) < 255) ++*slot;
    } else *slot = check << 16 | value << 8;
}
/* The members of this context's set, if it has at least two. */
static unsigned sieve_members(const SieveExpert *x, uint8_t members[SIEVE_MEMBERS], unsigned *streak)
{
    if (!x->slots) return 0;
    uint64_t slot = x->slots[x->context >> (32 - HASH_BITS)];
    unsigned count = (unsigned)(slot >> 32 & 255);
    if (slot >> 48 != (x->context & 0xffff) || count < 2) return 0;
    *streak = (unsigned)(slot >> 40 & 255);
    for (unsigned i = 0; i < count; ++i) members[i] = (uint8_t)(slot >> (8 * i));
    return count;
}
static void sieve_update(SieveExpert *x, unsigned value)
{
    if (!x->slots) return;
    uint64_t *slot = &x->slots[x->context >> (32 - HASH_BITS)], check = x->context & 0xffff;
    if (*slot >> 48 != check) { *slot = check << 48 | UINT64_C(1) << 32 | value; return; }
    unsigned count = (unsigned)(*slot >> 32 & 255), streak = (unsigned)(*slot >> 40 & 255), found = count;
    uint8_t members[SIEVE_MEMBERS + 1];
    for (unsigned i = 0; i < count; ++i) {
        members[i] = (uint8_t)(*slot >> (8 * i));
        if (members[i] == value) found = i;
    }
    /* Move the byte to the front; a new one pushes the oldest out. */
    if (found == count) { streak = 0; if (count < SIEVE_MEMBERS) ++count; found = count - 1; }
    else if (streak < 255) ++streak;
    for (unsigned i = found; i; --i) members[i] = members[i - 1];
    members[0] = (uint8_t)value;
    uint64_t packed = check << 48 | (uint64_t)streak << 40 | (uint64_t)count << 32;
    for (unsigned i = 0; i < count; ++i) packed |= (uint64_t)members[i] << (8 * i);
    *slot = packed;
}
static void research_update(ResearchExperts *r, unsigned value)
{
    for (unsigned e = 0; e < HASH_EXPERTS; ++e) hash_update(&r->hashed[e], value);
    for (unsigned e = 0; e < SIEVE_EXPERTS; ++e) sieve_update(&r->sieves[e], value);
    r->recent = r->recent << 8 | value;
    r->masked = r->masked << 8 | (value >= '0' && value <= '9' ? '0' : value);
    bool letter = (value | 32) - 'a' < 26u || value >= 128;
    if (letter) r->word = (r->word + (value | 32) + 1) * 0x2F0B3A55u;
    else if (r->word) { r->earlier_word = r->previous_word; r->previous_word = r->word; r->word = 0; }
    r->word_length = letter ? r->word_length + (r->word_length < 7) : 0;
    r->previous_byte = value;
    research_contexts(r);
}
static unsigned copy_base_level(uint64_t before, uint64_t total)
{
    /* Share of probability the base gives to every OTHER byte, in 1/256ths. */
    uint64_t rest = (total - before) * 256;
    return rest > total * 240 ? 0 : rest > total * 192 ? 1 : rest > total * 128 ? 2 :
           rest > total * 64 ? 3 : rest > total * 16 ? 4 : rest > total * 4 ? 5 :
           rest > total ? 6 : 7;
}
static unsigned streak_level(unsigned streak)
{
    return streak < 4 ? streak : streak < 8 ? 4 : streak < 16 ? 5 : streak < 64 ? 6 : 7;
}
static CopyBucket *hash_bucket(HashExpert *x, unsigned streak, uint64_t before, uint64_t total)
{
    return &x->buckets[streak_level(streak)][copy_base_level(before, total)];
}
static unsigned sse_level(uint64_t before, uint64_t total)
{
    unsigned level;
    if (before * 2 < total) level = (unsigned)(before * 16 / total);   /* 0..7: below one half */
    else {
        uint64_t rest = total - before;
        level = 8;
        while (level < SSE_LEVELS - 1 && rest * 4 <= total) { rest *= 2; ++level; }
    }
    return level;
}
/* ---- number experts -----------------------------------------------------
 * Templated text states numbers that follow from numbers already written: a
 * unit conversion, a quotient of two counts, a difference, "100 minus the
 * rest". Nothing here knows any template. For every place a number appears
 * (identified by the text before it, with numbers collapsed), the codec keeps
 * a small set of candidate relations to the previous numbers and counts how
 * often each has reproduced the number exactly. The best one predicts the
 * next number's digits; a second expert restricts a percentage to the values
 * a whole count over an earlier number can produce. Values are integers in
 * millionths; nothing is floating point. Screening only: the 16 MiB slot
 * table is not counted in the model budget. */
#define NUMBER_HISTORY 24                  /* earlier numbers kept */
#define NUMBER_NEAR 12                     /* of those, how many relations may use */
#define NUMBER_TEXT 24
#define NUMBER_SLOT_BITS 11
#define NUMBER_HUNDRED UINT64_C(100000000) /* 100 in millionths */
#define NUMBER_NONE UINT64_MAX
enum { RELATION_RATIO, RELATION_COMPLEMENT, RELATION_DIFFERENCE, RELATION_REMAINDER, RELATION_STEP };

/* value ~ R * basis, with R estimated as sum_value / sum_basis. */
typedef struct { uint64_t sum_value, sum_basis; uint8_t streak, strikes; } NumberRatio;

typedef struct {
    uint8_t strength, decimals, commas;         /* format of the last number seen here */
    uint8_t family, first, second, streak;      /* best relation and its exact-hit streak */
    uint8_t denominator, denominator_streak;    /* best whole-count denominator */
    uint8_t differences[NUMBER_NEAR][NUMBER_NEAR];   /* number[first] - number[second] */
    uint8_t remainders[6];                           /* 100 - the last n+1 numbers */
    uint8_t denominators[NUMBER_HISTORY];
    uint8_t step_streak;                             /* last number here + step */
    uint64_t last;
    int64_t step;
    /* [0] value, [1] 100 - value; basis is number[first] / number[second], or
     * number[first] alone when second == NUMBER_NEAR. */
    NumberRatio ratios[2][NUMBER_NEAR][NUMBER_NEAR + 1];
} NumberSlot;

typedef struct {
    NumberSlot *slots;
    uint32_t checks[1 << NUMBER_SLOT_BITS];     /* context owning each slot; 0 = empty */
    unsigned __int128 collapsed;                /* last 16 bytes, each number shown as one '0' */
    uint64_t values[NUMBER_HISTORY];
    uint8_t decimals[NUMBER_HISTORY];
    unsigned count;
    char text[NUMBER_TEXT + 1];                 /* the number being read, as written */
    unsigned length;
    bool pending;                               /* text ends in a separator not yet confirmed */
    bool skipping, after_letter;                /* digits glued to a word are not numbers */
    bool stepping;                              /* "step" relations may be chosen */
    uint32_t context;                           /* where the current or next number sits */
    NumberSlot *slot;
    char predicted[48];
    unsigned predicted_length;
    CopyBucket relation_buckets[HASH_STREAK_LEVELS][4][COPY_BASE_LEVELS];
    CopyBucket lattice_buckets[HASH_STREAK_LEVELS][10][COPY_BASE_LEVELS];
} NumberExperts;

static uint64_t number_back(const NumberExperts *n, unsigned back)
{
    return n->values[(n->count - 1 - back) % NUMBER_HISTORY];
}
/* The number `back` places ago if it was a whole number, else 0. */
static uint64_t number_whole(const NumberExperts *n, unsigned back)
{
    if (back >= n->count || n->decimals[(n->count - 1 - back) % NUMBER_HISTORY]) return 0;
    return number_back(n, back) / 1000000;
}
static uint64_t number_power(unsigned exponent)
{
    uint64_t result = 1;
    while (exponent--) result *= 10;
    return result;
}
static bool number_basis(const NumberExperts *n, unsigned first, unsigned second, uint64_t *basis)
{
    if (first >= n->count) return false;
    uint64_t a = number_back(n, first);
    if (second == NUMBER_NEAR) { *basis = a; return true; }
    if (second == first || second >= n->count) return false;
    uint64_t b = number_back(n, second);
    if (!b) return false;
    unsigned __int128 quotient = ((unsigned __int128)a << 32) / b;
    if (quotient >> 62) return false;
    *basis = (uint64_t)quotient;
    return true;
}
static uint64_t number_ratio_value(const NumberRatio *r, uint64_t basis)
{
    if (!basis) return 0;
    if (!r->sum_basis) return NUMBER_NONE;
    unsigned __int128 value = (unsigned __int128)r->sum_value * basis / r->sum_basis;
    return value >> 62 ? NUMBER_NONE : (uint64_t)value;
}
static uint64_t number_complement(uint64_t value)
{
    return value > NUMBER_HUNDRED ? NUMBER_NONE : NUMBER_HUNDRED - value;
}
/* What one relation says the next number is, in millionths. */
static uint64_t number_hypothesis(const NumberExperts *n, const NumberSlot *s, unsigned family,
                                  unsigned first, unsigned second)
{
    uint64_t basis, value;
    if (family == RELATION_RATIO || family == RELATION_COMPLEMENT) {
        if (!number_basis(n, first, second, &basis)) return NUMBER_NONE;
        value = number_ratio_value(&s->ratios[family][first][second], basis);
        return family == RELATION_RATIO ? value : number_complement(value);
    }
    if (family == RELATION_DIFFERENCE) {
        if (first >= n->count || second >= n->count) return NUMBER_NONE;
        uint64_t a = number_back(n, first), b = number_back(n, second);
        return a >= b ? a - b : NUMBER_NONE;
    }
    if (family == RELATION_STEP)
        return s->step < 0 && (uint64_t)-s->step > s->last ? NUMBER_NONE : s->last + (uint64_t)s->step;
    if (first >= n->count) return NUMBER_NONE;
    value = 0;
    for (unsigned i = 0; i <= first; ++i) value += number_back(n, i);
    return number_complement(value);
}
/* Does `predicted`, rounded to the printed precision, equal the printed value? */
static bool number_same(uint64_t predicted, uint64_t value, uint64_t unit)
{
    return predicted < (UINT64_C(1) << 62) && (predicted + unit / 2) / unit == value / unit;
}
static uint8_t number_streak(uint8_t streak, bool hit)
{
    return !hit ? 0 : streak < 255 ? streak + 1 : 255;
}

static void number_learn(NumberExperts *n, NumberSlot *s, uint64_t value, unsigned decimals)
{
    uint64_t unit = number_power(6 - decimals);
    /* Sequences: ids, years, list numbers. Learned always, used only if asked. */
    int64_t step = (int64_t)(value - s->last);
    s->step_streak = number_streak(s->step_streak, step == s->step);
    s->step = step;
    s->last = value;
    s->streak = 0;
    if (n->stepping && s->step_streak) { s->streak = s->step_streak; s->family = RELATION_STEP; }
#define NUMBER_CONSIDER(count, kind, a, b) \
    if ((count) > s->streak) { s->streak = (count); s->family = (kind); s->first = (uint8_t)(a); s->second = (uint8_t)(b); }
    for (unsigned first = 0; first < NUMBER_NEAR; ++first)
        for (unsigned second = 0; second < NUMBER_NEAR; ++second) {
            if (first == second) continue;
            uint8_t *streak = &s->differences[first][second];
            *streak = number_streak(*streak, number_same(number_hypothesis(n, s, RELATION_DIFFERENCE, first, second), value, unit));
            NUMBER_CONSIDER(*streak, RELATION_DIFFERENCE, first, second)
        }
    for (unsigned last = 0; last < 6; ++last) {
        uint8_t *streak = &s->remainders[last];
        *streak = number_streak(*streak, number_same(number_hypothesis(n, s, RELATION_REMAINDER, last, 0), value, unit));
        NUMBER_CONSIDER(*streak, RELATION_REMAINDER, last, 0)
    }
    for (unsigned first = 0; first < NUMBER_NEAR; ++first)
        for (unsigned second = 0; second <= NUMBER_NEAR; ++second) {
            uint64_t basis;
            bool known = number_basis(n, first, second, &basis);
            for (unsigned family = 0; family < 2; ++family) {
                NumberRatio *r = &s->ratios[family][first][second];
                uint64_t target = family ? number_complement(value) : value;
                if (target == NUMBER_NONE) { r->streak = 0; continue; }
                if (!known) continue;
                uint64_t predicted = number_ratio_value(r, basis);
                bool exact = number_same(family && predicted != NUMBER_NONE ? number_complement(predicted) : predicted, value, unit);
                if (!basis) r->streak = number_streak(r->streak, exact);
                else {
                    uint64_t gap = predicted == NUMBER_NONE ? NUMBER_NONE :
                                   predicted > target ? predicted - target : target - predicted;
                    if (gap <= target / 64 + unit) {
                        /* Consistent: refine the ratio with this sample. */
                        r->sum_value += target;
                        r->sum_basis += basis;
                        r->strikes = 0;
                        while ((r->sum_value | r->sum_basis) >> 61) { r->sum_value >>= 1; r->sum_basis >>= 1; }
                        r->streak = exact ? number_streak(r->streak, true) : r->streak / 2;
                    } else {
                        /* Two outliers in a row restart the estimate. */
                        r->streak = 0;
                        if (!r->sum_basis || ++r->strikes >= 2) {
                            r->sum_value = target;
                            r->sum_basis = basis;
                            r->strikes = 0;
                        }
                    }
                }
                NUMBER_CONSIDER(r->streak, family, first, second)
            }
        }
#undef NUMBER_CONSIDER
    /* A percentage printed to d decimals is a whole count over a denominator
     * only if some count rounds to it. Larger denominators prove nothing. */
    if (decimals && value <= NUMBER_HUNDRED) {
        uint64_t steps = 100 * number_power(decimals), shown = value / unit;
        s->denominator_streak = 0;
        for (unsigned back = 0; back < NUMBER_HISTORY; ++back) {
            uint64_t whole = number_whole(n, back);
            if (whole >= 2 && whole < steps) {
                bool hit = false;
                uint64_t centre = shown * whole / steps;
                for (uint64_t count = centre ? centre - 1 : 0; count <= centre + 2 && count <= whole; ++count)
                    if ((2 * steps * count + whole) / (2 * whole) == shown) hit = true;
                s->denominators[back] = number_streak(s->denominators[back], hit);
            }
            if (s->denominators[back] > s->denominator_streak) {
                s->denominator_streak = s->denominators[back];
                s->denominator = (uint8_t)back;
            }
        }
    }
}

/* Write `value` rounded to `decimals`, as the template prints it. */
static unsigned number_format(uint64_t value, unsigned decimals, bool commas, char *out)
{
    uint64_t unit = number_power(6 - decimals), rounded = (value + unit / 2) / unit;
    char digits[24];
    unsigned count = 0, length = 0;
    do { digits[count++] = (char)('0' + rounded % 10); rounded /= 10; } while (rounded || count <= decimals);
    for (unsigned i = count; i--; ) {
        out[length++] = digits[i];
        if (i == decimals && decimals) out[length++] = '.';
        else if (commas && i > decimals && (i - decimals) % 3 == 0) out[length++] = ',';
    }
    return length;
}

static uint32_t number_context(const NumberExperts *n)
{
    uint64_t low = (uint64_t)n->collapsed, high = (uint64_t)(n->collapsed >> 64);
    return research_hash(low ^ high * UINT64_C(0xD6E8FEB86659FD93), 6) | 1;
}

/* Before each byte outside a number: find what is known about a number
 * starting here and work out what the best relation says it will be. */
static void number_prepare(NumberExperts *n)
{
    if (n->length) return;
    n->context = number_context(n);
    uint32_t index = n->context >> (32 - NUMBER_SLOT_BITS);
    n->slot = n->checks[index] == n->context ? &n->slots[index] : NULL;
    n->predicted_length = 0;
    if (!n->slot || !n->slot->streak) return;
    const NumberSlot *s = n->slot;
    uint64_t value = number_hypothesis(n, s, s->family, s->first, s->second);
    if (value < (UINT64_C(1) << 60)) n->predicted_length = number_format(value, s->decimals, s->commas, n->predicted);
}
/* The next character of the predicted number, while what has been written
 * agrees with it; otherwise -1. */
static int number_expected(const NumberExperts *n)
{
    if (n->length >= n->predicted_length || memcmp(n->text, n->predicted, n->length)) return -1;
    return (unsigned char)n->predicted[n->length];
}
/* Inside the decimals of a percentage: which digits can come next if it is a
 * whole count over the learned denominator. Bit d set = digit d possible;
 * 0 = nothing useful to say. */
static unsigned number_feasible_digits(const NumberExperts *n)
{
    const NumberSlot *s = n->slot;
    if (!n->length || n->length > 12 || !s || s->denominator_streak < 2 || !s->decimals) return 0;
    uint64_t steps = 100 * number_power(s->decimals), whole = number_whole(n, s->denominator);
    if (whole < 2 || whole >= steps) return 0;
    uint64_t prefix = 0;
    unsigned typed = 0;
    bool point = false;
    for (unsigned i = 0; i < n->length; ++i) {
        if (n->text[i] == '.') point = true;
        else if (n->text[i] != ',') { prefix = prefix * 10 + (uint64_t)(n->text[i] - '0'); typed += point; }
    }
    if (!point || typed >= s->decimals) return 0;
    uint64_t span = number_power(s->decimals - typed), low = prefix * span, high = low + span - 1;
    if (low > steps) return 0;
    uint64_t first = low * whole / steps, last = high * whole / steps + 2;
    if (first) --first;
    if (last > whole) last = whole;
    if (last < first || last - first > 64) return 0;
    unsigned digits = 0;
    for (uint64_t count = first; count <= last; ++count) {
        uint64_t shown = (2 * steps * count + whole) / (2 * whole);
        if (shown >= low && shown <= high) digits |= 1u << (shown / (span / 10) % 10);
    }
    return digits == 0x3ff ? 0 : digits;
}

static void number_finish(NumberExperts *n)
{
    unsigned length = n->length - n->pending;
    if (n->pending) n->collapsed = n->collapsed << 8 | (unsigned char)n->text[length];
    n->length = 0;
    n->pending = false;
    uint64_t mantissa = 0;
    unsigned decimals = 0, whole_digits = 0, group = 0;
    bool point = false, commas = false, valid = true;
    for (unsigned i = 0; i < length; ++i) {
        char c = n->text[i];
        if (c == ',') {
            if (group > 3 || (commas && group != 3)) valid = false;
            commas = true;
            group = 0;
        } else if (c == '.') point = true;
        else {
            mantissa = mantissa * 10 + (uint64_t)(c - '0');
            if (point) ++decimals; else { ++whole_digits; ++group; }
        }
    }
    if (commas && group != 3) valid = false;
    if (!valid || whole_digits + decimals > 12 || decimals > 6) return;
    uint64_t value = mantissa * number_power(6 - decimals);
    uint32_t index = n->context >> (32 - NUMBER_SLOT_BITS);
    NumberSlot *s = &n->slots[index];
    if (n->checks[index] != n->context) {
        /* A slot that has been predicting well resists replacement. */
        if (n->checks[index] && s->strength) { --s->strength; s = NULL; }
        else {
            memset(s, 0, sizeof(*s));
            s->commas = 1;
            n->checks[index] = n->context;
        }
    }
    if (s) {
        number_learn(n, s, value, decimals);
        s->decimals = (uint8_t)decimals;
        if (whole_digits > 3) s->commas = commas;
        s->strength = s->streak > s->denominator_streak ? s->streak : s->denominator_streak;
    }
    n->values[n->count % NUMBER_HISTORY] = value;
    n->decimals[n->count % NUMBER_HISTORY] = (uint8_t)decimals;
    ++n->count;
}

/* After each byte: follow the number being written, and keep the context in
 * which every number, however long, appears as a single '0'. A ',' or '.'
 * belongs to the number only if a digit follows it. */
static void number_update(NumberExperts *n, unsigned value)
{
    bool digit = value - '0' < 10u;
    if (n->length) {
        if (digit && n->length < NUMBER_TEXT) {
            n->text[n->length++] = (char)value;
            n->pending = false;
            return;
        }
        if (digit) {                 /* too long to be worth modelling */
            n->length = 0;
            n->pending = false;
            n->skipping = true;
            return;
        }
        if ((value == ',' || value == '.') && !n->pending && n->length < NUMBER_TEXT &&
            !memchr(n->text, '.', n->length)) {
            n->text[n->length++] = (char)value;
            n->pending = true;
            return;
        }
        number_finish(n);
    }
    if (digit) {
        if (n->skipping || n->after_letter) n->skipping = true;
        else { n->text[0] = (char)value; n->length = 1; }
        if ((n->collapsed & 255) != '0') n->collapsed = n->collapsed << 8 | '0';
    } else {
        n->skipping = false;
        n->collapsed = n->collapsed << 8 | value;
    }
    n->after_letter = (value | 32) - 'a' < 26u || value >= 128;
}

/* ---- learned-weight mixer ------------------------------------------------
 * Everything above names one byte (or a small set) and overrides the base
 * model. That cannot help where no single byte is likely. The mixer instead
 * blends complete opinions. The byte is coded as eight yes/no decisions down
 * a binary tree; at each decision every input states its log-odds, a weighted
 * sum of those gives the coded probability, and the weights move a little
 * toward whichever inputs were right. Inputs:
 *   - the chain of experts above (so the mixer starts out equal to it);
 *   - plain BOA;
 *   - each BOA context length on its own, as raw counts;
 *   - "tables": six hashed contexts BOA does not have, each remembering up
 *     to four bytes with small counts;
 *   - every expert that names a byte, separately, at its own learned
 *     confidence (they also act through the chain).
 * Counts are turned into log-odds by a learned table (how often was the bit
 * set when the counts looked like this?), started from the counts' own
 * estimate. Four weight sets are chosen by different circumstances and a
 * final small mixer blends the four. Integer arithmetic throughout. The
 * tables (32 MiB each) are NOT counted in the model budget. */
#define MIX_ORDERS 6
#define MIX_TABLES 6
#define MIX_DEPTHS 8                       /* counts are calibrated separately for each bit of the byte */
#define MIX_COUNTED (MIX_ORDERS + MIX_TABLES)
#define MIX_NAMERS (HASH_EXPERTS + COPY_EXPERTS + 1)   /* experts that name one byte */
#define MIX_INPUTS (2 + MIX_COUNTED + MIX_NAMERS + 1)   /* chain, plain, counted, namers, constant */
#define MIX_SELECTORS 4
#define MIX_LIMIT 4095                     /* log-odds are in 1/256 bit, held within +-16 bits */
#define MIX_LEVELS 23
#define MIX_ONE (1 << 20)                  /* weight 1.0 */
#ifndef MIX_RATE
#define MIX_RATE 32
#endif
#ifndef MIX_FINAL_RATE
#define MIX_FINAL_RATE 2
#endif
#ifndef MIX_MAP_LIMIT
#define MIX_MAP_LIMIT 255
#endif
#ifndef MIX_DECAY
#define MIX_DECAY 1
#endif

typedef struct {
    uint64_t *slots;       /* check:16 | four entries of count:4 symbol:8 */
    uint32_t context;
    uint8_t symbols[4], counts[4];   /* this context's entries, unpacked */
    unsigned used;
} CountTable;

typedef struct {
    uint64_t masses[2][512];           /* chain and plain BOA; [1] is the root, leaves at 256 + byte */
    uint32_t counts[MIX_ORDERS][512];  /* the same tree of BOA's frequencies per context length */
    bool active[MIX_ORDERS], single[MIX_ORDERS];
    CountTable tables[MIX_TABLES];
    int named[MIX_NAMERS], strength[MIX_NAMERS];   /* byte each expert names (-1: none) and its log-odds */
    CopyBucket calibration[MIX_COUNTED][MIX_DEPTHS][2][MIX_LEVELS][MIX_LEVELS];
    int32_t *weights[MIX_SELECTORS];   /* [set][input] */
    int32_t final[64][MIX_SELECTORS];
    /* the decision being coded */
    int inputs[MIX_INPUTS], stretched[MIX_SELECTORS];
    unsigned probabilities[MIX_SELECTORS], probability;
    CopyBucket *calibrated[MIX_COUNTED];
    int32_t *chosen[MIX_SELECTORS], *final_chosen;
} Mixer;

static const unsigned mix_sets[MIX_SELECTORS] = {256, 7 * 4 * 2 * 8, 65536, 8 * 5 * 2 * 8};
static uint16_t mix_log_table[4097];               /* 256 * log2(1 + i/4096) */
static uint16_t mix_squash_table[2 * MIX_LIMIT + 1];

/* 256 * log2(x) for x >= 1. */
static int mix_log(uint64_t x)
{
    unsigned top = 63 - (unsigned)__builtin_clzll(x);
    uint64_t aligned = top >= 12 ? x >> (top - 12) : x << (12 - top);
    return (int)(top * 256 + mix_log_table[aligned & 4095]);
}
static int mix_clamp(int64_t value)
{
    return value > MIX_LIMIT ? MIX_LIMIT : value < -MIX_LIMIT ? -MIX_LIMIT : (int)value;
}
/* Probability of a one, in 1/65536ths, for the given log-odds. */
static unsigned mix_squash(int stretched)
{
    return mix_squash_table[stretched + MIX_LIMIT];
}
static unsigned mix_level(unsigned count)
{
    if (count < 5) return count;
    unsigned top = 31 - (unsigned)__builtin_clz(count);
    unsigned level = 5 + 2 * (top - 2) + (count >> (top - 1) & 1);
    return level < MIX_LEVELS ? level : MIX_LEVELS - 1;
}
static void mix_initialize(Mixer *x, bool tables)
{
    /* Binary logarithm by repeated squaring, so the tables are identical on
     * every host. The squashing table is the logarithm inverted. */
    for (unsigned i = 0; i < 4096; ++i) {
        uint64_t value = (UINT64_C(4096) + i) << 50;   /* 1.0 is 2^62 */
        unsigned fraction = 0;
        for (unsigned bit = 0; bit < 16; ++bit) {
            value = (uint64_t)(((unsigned __int128)value * value) >> 62);
            fraction <<= 1;
            if (value >> 63) { value >>= 1; fraction |= 1; }
        }
        mix_log_table[i] = (uint16_t)((fraction + 128) >> 8);
    }
    mix_log_table[4096] = 256;
    unsigned low = 1, high = 1;   /* first and last probability whose log-odds round to d */
    for (int d = -MIX_LIMIT; d <= MIX_LIMIT; ++d) {
        while (high < 65535 && mix_log(high + 1) - mix_log(65535 - high) <= d) ++high;
        while (low < 65535 && mix_log(low) - mix_log(65536 - low) < d) ++low;
        mix_squash_table[d + MIX_LIMIT] = (uint16_t)((low + high) / 2);
    }
    for (unsigned s = 0; s < MIX_SELECTORS; ++s) {
        x->weights[s] = model_calloc((size_t)mix_sets[s] * MIX_INPUTS, sizeof(int32_t));
        for (unsigned set = 0; set < mix_sets[s]; ++set) x->weights[s][(size_t)set * MIX_INPUTS] = MIX_ONE;
    }
    for (unsigned set = 0; set < 64; ++set)
        for (unsigned s = 0; s < MIX_SELECTORS; ++s) x->final[set][s] = MIX_ONE / MIX_SELECTORS;
    unsigned lowest[MIX_LEVELS];
    for (unsigned count = 2047; count + 1; --count) lowest[mix_level(count)] = count;
    for (unsigned zeros = 0; zeros < MIX_LEVELS; ++zeros)
        for (unsigned ones = 0; ones < MIX_LEVELS; ++ones) {
            unsigned a = lowest[zeros], b = lowest[ones];
            CopyBucket start = {.seen = 12, .hits = (uint16_t)((12 * (16 * b + 6) + (8 * (a + b) + 6)) / (16 * (a + b) + 12))};
            for (unsigned input = 0; input < MIX_COUNTED; ++input)
                for (unsigned depth = 0; depth < MIX_DEPTHS; ++depth)
                    x->calibration[input][depth][0][zeros][ones] = x->calibration[input][depth][1][zeros][ones] = start;
        }
    if (tables)
        for (unsigned t = 0; t < MIX_TABLES; ++t)
            x->tables[t].slots = model_calloc((size_t)1 << HASH_BITS, sizeof(uint64_t));
}

static void count_load(CountTable *t, uint32_t context)
{
    t->context = context;
    t->used = 0;
    if (!t->slots) return;
    uint64_t slot = t->slots[context >> (32 - HASH_BITS)];
    if (slot >> 48 != (context & 0xffff)) return;
    for (unsigned k = 0; k < 4; ++k) {
        unsigned entry = (unsigned)(slot >> (12 * k)) & 4095;
        if (!(entry >> 8)) break;
        t->symbols[t->used] = (uint8_t)entry;
        t->counts[t->used++] = (uint8_t)(entry >> 8);
    }
}
/* Record the byte that followed the loaded context. */
static void count_update(CountTable *t, unsigned value)
{
    if (!t->slots) return;
    unsigned found = t->used, weakest = 0;
    for (unsigned k = 0; k < t->used; ++k) {
        if (t->symbols[k] == value) found = k;
        if (t->counts[k] <= t->counts[weakest]) weakest = k;
    }
    if (found == t->used) {
        if (t->used < 4) ++t->used;
        else found = weakest;
        t->symbols[found] = (uint8_t)value;
        t->counts[found] = 0;
    }
    if (++t->counts[found] > 15)
        for (unsigned k = 0; k < t->used; ++k) t->counts[k] = (uint8_t)((t->counts[k] + 1) / 2);
    if (MIX_DECAY)
        for (unsigned k = 0; k < t->used; ++k)
            if (k != found && t->counts[k] > 2) t->counts[k] = (uint8_t)(t->counts[k] / 2 + 1);
    uint64_t packed = (uint64_t)(t->context & 0xffff) << 48;
    for (unsigned k = 0; k < t->used; ++k)
        packed |= (uint64_t)(t->counts[k] << 8 | t->symbols[k]) << (12 * k);
    t->slots[t->context >> (32 - HASH_BITS)] = packed;
}

/* Build the per-byte trees. `chain` is the experts' final distribution; the
 * plain one was stored at masses[1] + 256 before the experts changed it. */
static void mix_prepare(Mixer *x, const uint64_t chain[256], int order)
{
    memcpy(x->masses[0] + 256, chain, 256 * sizeof(*chain));
    for (unsigned m = 0; m < 2; ++m)
        for (unsigned n = 255; n; --n) x->masses[m][n] = x->masses[m][2 * n] + x->masses[m][2 * n + 1];
    for (int i = 0; i < MIX_ORDERS; ++i) {
        x->active[i] = i <= order && active_contexts[i]->symbols;
        if (!x->active[i]) continue;
        uint32_t *counts = x->counts[i];
        memset(counts, 0, sizeof(x->counts[i]));
        for (const BoaSymbol *s = active_contexts[i]->symbols; s; s = s->next) counts[256 + s->symbol] = s->frequency;
        for (unsigned n = 255; n; --n) counts[n] = counts[2 * n] + counts[2 * n + 1];
        x->single[i] = active_contexts[i]->distinct_symbols == 1;
    }
}
/* An expert naming `byte` in the situation `bucket` (NULL: it is silent). */
static void mix_name(Mixer *x, unsigned expert, int byte, const CopyBucket *bucket)
{
    x->named[expert] = bucket ? byte : -1;
    if (bucket) x->strength[expert] = mix_clamp(mix_log(16u * bucket->hits + 8) -
                                                mix_log(16u * (bucket->seen - bucket->hits) + 8));
}
/* Log-odds for one counted input, given how often each branch was taken. */
static int mix_counted(Mixer *x, unsigned input, unsigned bit, unsigned zeros, unsigned ones, bool single)
{
    x->calibrated[input] = NULL;
    if (!zeros && !ones) return 0;
    CopyBucket *bucket = x->calibrated[input] =
        &x->calibration[input][bit % MIX_DEPTHS][single][mix_level(zeros)][mix_level(ones)];
    return mix_clamp(mix_log(16u * bucket->hits + 8) - mix_log(16u * (bucket->seen - bucket->hits) + 8));
}
/* Probability, in 1/65536ths, that the next bit is one. `node` is 1 followed
 * by the bits already known; `bit` counts down from 7. */
static unsigned mix_predict(Mixer *x, unsigned node, unsigned bit, const unsigned sets[MIX_SELECTORS],
                            unsigned final_set)
{
    unsigned child = node * 2;
    int *in = x->inputs;
    for (unsigned m = 0; m < 2; ++m)
        in[m] = mix_clamp(mix_log(x->masses[m][child + 1]) - mix_log(x->masses[m][child]));
    for (unsigned i = 0; i < MIX_ORDERS; ++i) {
        x->calibrated[i] = NULL;
        in[2 + i] = x->active[i] ? mix_counted(x, i, bit, x->counts[i][child], x->counts[i][child + 1], x->single[i]) : 0;
    }
    for (unsigned t = 0; t < MIX_TABLES; ++t) {
        const CountTable *table = &x->tables[t];
        unsigned zeros = 0, ones = 0;
        for (unsigned k = 0; k < table->used; ++k) {
            unsigned branch = (256u | table->symbols[k]) >> bit;
            if (branch == child + 1) ones += table->counts[k];
            else if (branch == child) zeros += table->counts[k];
        }
        in[2 + MIX_ORDERS + t] = mix_counted(x, MIX_ORDERS + t, bit, zeros, ones, table->used == 1);
    }
    for (unsigned e = 0; e < MIX_NAMERS; ++e) {
        int *input = &in[2 + MIX_COUNTED + e];
        *input = 0;
        if (x->named[e] < 0 || (256u | (unsigned)x->named[e]) >> (bit + 1) != node) continue;
        *input = x->named[e] >> bit & 1 ? x->strength[e] : -x->strength[e];
    }
    in[MIX_INPUTS - 1] = 256;
    int64_t last = 0;
    for (unsigned s = 0; s < MIX_SELECTORS; ++s) {
        int64_t sum = 0;
        x->chosen[s] = x->weights[s] + (size_t)sets[s] * MIX_INPUTS;
        for (unsigned i = 0; i < MIX_INPUTS; ++i) sum += (int64_t)x->chosen[s][i] * in[i];
        x->stretched[s] = mix_clamp(sum / MIX_ONE);
        x->probabilities[s] = mix_squash(x->stretched[s]);
    }
    x->final_chosen = x->final[final_set];
    for (unsigned s = 0; s < MIX_SELECTORS; ++s) last += (int64_t)x->final_chosen[s] * x->stretched[s];
    return x->probability = mix_squash(mix_clamp(last / MIX_ONE));
}
static int32_t mix_weight(int64_t weight)
{
    const int64_t limit = INT64_C(64) * MIX_ONE;
    return (int32_t)(weight > limit ? limit : weight < -limit ? -limit : weight);
}
/* Move every weight used for this decision toward the inputs that were right. */
static void mix_learn(Mixer *x, unsigned bit)
{
    int64_t target = (int64_t)bit << 16, error = target - x->probability;
    for (unsigned s = 0; s < MIX_SELECTORS; ++s)
        x->final_chosen[s] = mix_weight(x->final_chosen[s] + error * x->stretched[s] * MIX_FINAL_RATE / 65536);
    for (unsigned s = 0; s < MIX_SELECTORS; ++s) {
        error = target - x->probabilities[s];
        for (unsigned i = 0; i < MIX_INPUTS; ++i)
            x->chosen[s][i] = mix_weight(x->chosen[s][i] + error * x->inputs[i] * MIX_RATE / 65536);
    }
    for (unsigned input = 0; input < MIX_COUNTED; ++input) {
        CopyBucket *bucket = x->calibrated[input];
        if (!bucket) continue;
        if (bucket->seen >= MIX_MAP_LIMIT) { bucket->seen /= 2; bucket->hits /= 2; }
        ++bucket->seen;
        bucket->hits += bit;
    }
}

/* A final correction: given a small context and the mixer's probability, what
 * has the bit actually been? Each context holds 33 points along the log-odds
 * axis; the answer is read between the two nearest and the nearer one learns. */
#define REFINE_POINTS 33
#ifndef REFINE_RATE
#define REFINE_RATE 6
#endif
typedef struct { uint16_t *cells; size_t at; } Refiner;
static void refine_initialize(Refiner *r, size_t contexts)
{
    r->cells = model_calloc(contexts * REFINE_POINTS, sizeof(uint16_t));
    for (size_t c = 0; c < contexts; ++c)
        for (int j = 0; j < REFINE_POINTS; ++j)
            r->cells[c * REFINE_POINTS + (size_t)j] = (uint16_t)mix_squash(mix_clamp((j - 16) * 256));
}
static unsigned refine(Refiner *r, unsigned probability, size_t context)
{
    unsigned position = (unsigned)(mix_clamp(mix_log(probability) - mix_log(65536 - probability)) + 4096);
    unsigned weight = position & 255;
    const uint16_t *cell = &r->cells[context * REFINE_POINTS + (position >> 8)];
    r->at = (size_t)(cell - r->cells) + (weight >= 128);
    return (cell[0] * (256 - weight) + cell[1] * weight) >> 8;
}
static void refine_learn(Refiner *r, unsigned bit)
{
    int cell = r->cells[r->at];
    r->cells[r->at] = (uint16_t)(cell + ((bit ? 65535 : 0) - cell) / (1 << REFINE_RATE));
}

static unsigned copy_parse_features(const char *text)
{
    static const struct { const char *name; unsigned bit; } names[] = {
        {"off", 0}, {"on", FEATURE_COPY}, {"copy", FEATURE_COPY}, {"order6", FEATURE_ORDER6},
        {"skip", FEATURE_SKIP}, {"mask", FEATURE_MASK}, {"word", FEATURE_WORD},
        {"sse", FEATURE_SSE}, {"order8", FEATURE_ORDER8}, {"multi", FEATURE_COPY | FEATURE_MULTI},
        {"realign", FEATURE_COPY | FEATURE_REALIGN}, {"relate", FEATURE_RELATE},
        {"lattice", FEATURE_LATTICE}, {"sieve", FEATURE_SIEVE}, {"word2", FEATURE_WORD2},
        {"far", FEATURE_COPY | FEATURE_REALIGN | FEATURE_FAR}, {"step", FEATURE_RELATE | FEATURE_STEP},
        {"vote", FEATURE_VOTE}, {"mix", FEATURE_MIX}, {"tables", FEATURE_MIX | FEATURE_TABLES},
        {"refine", FEATURE_MIX | FEATURE_REFINE},
        {"round1", 63}, {"lean", FEATURE_LEAN}, {"all", FEATURE_ALL}};
    unsigned features = 0;
    while (*text) {
        size_t length = strcspn(text, ",");
        bool known = false;
        for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
            if (strlen(names[i].name) == length && !strncmp(text, names[i].name, length)) {
                features |= names[i].bit;
                known = true;
            }
        if (!known) die("features: off, on/copy, order6, skip, mask, word, sse, order8, multi, realign, "
                        "relate, lattice, sieve, word2, far, step, vote, mix, tables, refine, round1, lean, all "
                        "(comma separated)");
        text += length;
        if (*text == ',') ++text;
    }
    return features;
}

static uint32_t copy_read_u32(FILE *file)
{
    uint8_t b[4];
    if (fread(b, 1, 4, file) != 4) die("truncated experimental header");
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

/* Deliberately narrow interface: one file, no metadata, solid members or edits.
 * Format BXM2: magic, total budget MiB, output size, CRC32, copy-enabled flag,
 * payload size (all u32 LE), then the range-coded payload. The flag field
 * holds the FEATURE_* bits, so 0 and 1 keep their off/on meaning. */
static int copy_main(int argc, char **argv)
{
    if (argc != 7 || (strcmp(argv[2], "encode") && strcmp(argv[2], "decode")))
        die("usage: boa --experimental-copy encode|decode MEMORY INPUT OUTPUT FEATURES");
    bool encode = !strcmp(argv[2], "encode");
    unsigned memory = parse_model_memory(argv[3]);
    unsigned features = copy_parse_features(argv[6]);
    bool enabled = features & FEATURE_COPY;
    FILE *source = fopen(argv[4], "rb");
    if (!source) die("cannot open experimental input");
    struct stat metadata;
    if (fstat(fileno(source), &metadata) || !S_ISREG(metadata.st_mode) ||
        metadata.st_size < 0 || metadata.st_size > INT_MAX) die("experimental input must be below 2 GiB");
    unsigned size = metadata.st_size, expected_crc = 0;
    WideCoder coder = {.range = UINT64_MAX};
    if (!encode) {
        char magic[4];
        if (fread(magic, 1, 4, source) != 4 || memcmp(magic, "BXM2", 4)) die("not a BXM2 stream");
        if (copy_read_u32(source) != memory) die("experimental budget mismatch");
        size = copy_read_u32(source);
        expected_crc = copy_read_u32(source);
        if (copy_read_u32(source) != features) die("experimental feature mismatch");
        unsigned packed = copy_read_u32(source);
        if (size > INT_MAX || metadata.st_size < 24 || packed != metadata.st_size - 24 || packed < 8)
            die("invalid experimental stream length");
        coder.file = source;
        coder.remaining = packed;
        wide_start_decoding(&coder);
    }
    CopyMixer *mixer = model_calloc(1, sizeof(*mixer));
    copy_initialize(mixer, memory, features & FEATURE_MULTI, features & FEATURE_REALIGN, features & FEATURE_FAR);
    ResearchExperts *research = model_calloc(1, sizeof(*research));
    research_initialize(research, features);
    NumberExperts *numbers = NULL;
    if (features & (FEATURE_RELATE | FEATURE_LATTICE)) {
        numbers = model_calloc(1, sizeof(*numbers));
        numbers->slots = model_calloc((size_t)1 << NUMBER_SLOT_BITS, sizeof(NumberSlot));
        numbers->stepping = features & FEATURE_STEP;
    }
    Mixer *blend = NULL;
    if (features & FEATURE_MIX) {
        blend = model_calloc(1, sizeof(*blend));
        mix_initialize(blend, features & FEATURE_TABLES);
        for (unsigned t = 0; t < MIX_TABLES; ++t) count_load(&blend->tables[t], research->counted[t]);
    }
    Refiner refiners[2] = {{NULL, 0}};
    if (features & FEATURE_REFINE) {
        refine_initialize(&refiners[0], 65536);
        refine_initialize(&refiners[1], (size_t)1 << 18);
    }
    FILE *output = fopen(argv[5], "wbx");
    if (!output) die("experimental destination must not exist");
    unfinished_archive = argv[5];
    atexit(remove_unfinished_archive);
    if (encode) {
        write_bytes(output, "BXM2", 4);
        write_u32(output, memory); write_u32(output, size);
        write_u32(output, 0); write_u32(output, features); write_u32(output, 0);
        coder.file = output;
    }
    int order = 0;
    uint32_t crc = boa_crc_start();
    for (unsigned position = 0; position < size; ++position) {
        uint64_t mass[256];
        int8_t owners[256];
        int first, predictions[COPY_EXPERTS];
        CopyBucket *used[COPY_EXPERTS] = {NULL}, *hash_used[HASH_EXPERTS] = {NULL}, *sse_used = NULL;
        int hash_predictions[HASH_EXPERTS], sse_prediction = 0, number_prediction = -1, vote_prediction = 0;
        CopyBucket *vote_used = NULL, *number_used = NULL, *lattice_used = NULL, *sieve_used[SIEVE_EXPERTS] = {NULL};
        unsigned feasible = 0, sieve_counts[SIEVE_EXPERTS];
        uint8_t sieve_bytes[SIEVE_EXPERTS][SIEVE_MEMBERS];
        uint64_t total = copy_base_distribution(order, mass, owners, &first);
        if (blend) memcpy(blend->masses[1] + 256, mass, sizeof(mass));
        /* Sieves first (coarse), then the context experts, in a fixed order. */
        for (unsigned e = 0; e < SIEVE_EXPERTS; ++e) {
            unsigned streak = 0;
            sieve_counts[e] = sieve_members(&research->sieves[e], sieve_bytes[e], &streak);
            if (!sieve_counts[e]) continue;
            uint64_t before = 0;
            for (unsigned i = 0; i < sieve_counts[e]; ++i) before += mass[sieve_bytes[e][i]];
            sieve_used[e] = &research->sieves[e].buckets[sieve_counts[e]][streak_level(streak)]
                                [copy_base_level(before, total)];
            total = copy_apply_set(sieve_used[e], mass, total, sieve_bytes[e], sieve_counts[e], before);
        }
        for (unsigned e = 0; e < HASH_EXPERTS; ++e) {
            unsigned streak = 0;
            hash_predictions[e] = hash_predict(&research->hashed[e], &streak);
            if (hash_predictions[e] < 0) continue;
            hash_used[e] = hash_bucket(&research->hashed[e], streak, mass[hash_predictions[e]], total);
            total = copy_apply(hash_used[e], mass, total, (unsigned)hash_predictions[e]);
        }
        if (enabled) copy_predict_all(mixer, position, predictions);
        else for (unsigned e = 0; e < COPY_EXPERTS; ++e) predictions[e] = -1;
        /* Apply second candidates first, then the newest ones, short context
         * before long. An expert following the same source as a later one
         * adds nothing. */
        for (unsigned e = 0; e < COPY_EXPERTS; ++e) {
            CopyExpert *x = &mixer->experts[e];
            if (predictions[e] < 0) continue;
            bool duplicate = false;
            for (unsigned later = e + 1; later < COPY_EXPERTS; ++later)
                if (mixer->experts[later].pointer == x->pointer) duplicate = true;
            if (duplicate) continue;
            used[e] = copy_bucket(x, mass[predictions[e]], total);
            total = copy_apply(used[e], mass, total, (unsigned)predictions[e]);
        }
        if (numbers) {
            number_prepare(numbers);
            if (features & FEATURE_RELATE) number_prediction = number_expected(numbers);
            if (number_prediction >= 0) {
                unsigned place = numbers->length < 3 ? numbers->length : 3;
                number_used = &numbers->relation_buckets[streak_level(numbers->slot->streak)][place]
                                  [copy_base_level(mass[number_prediction], total)];
                total = copy_apply(number_used, mass, total, (unsigned)number_prediction);
            }
            if (features & FEATURE_LATTICE) feasible = number_feasible_digits(numbers);
            if (feasible) {
                uint64_t before = 0;
                uint8_t members[10];
                unsigned count = 0;
                for (unsigned d = 0; d < 10; ++d)
                    if (feasible >> d & 1) { members[count++] = (uint8_t)('0' + d); before += mass['0' + d]; }
                lattice_used = &numbers->lattice_buckets[streak_level(numbers->slot->denominator_streak)]
                                   [count][copy_base_level(before, total)];
                total = copy_apply_set(lattice_used, mass, total, members, count, before);
            }
        }
        if (research->vote) {
            /* Who agrees with the byte the chain of experts ended up favouring? */
            unsigned backers = 0, against = 0, bit = 0;
            for (int b = 1; b < 256; ++b) if (mass[b] > mass[vote_prediction]) vote_prediction = b;
            for (unsigned e = 0; e < HASH_EXPERTS; ++e, ++bit)
                if (hash_predictions[e] == vote_prediction) backers |= 1u << bit;
                else if (hash_predictions[e] >= 0) against = 1;
            for (unsigned e = 0; e < COPY_EXPERTS; ++e, ++bit)
                if (predictions[e] == vote_prediction) backers |= 1u << bit;
                else if (predictions[e] >= 0) against = 1;
            if (number_prediction == vote_prediction) backers |= 1u << bit;
            else if (number_prediction >= 0) against = 1;
            vote_used = &research->vote[backers][against][sse_level(mass[vote_prediction], total)];
            total = copy_apply(vote_used, mass, total, (unsigned)vote_prediction);
        }
        if (research->sse) {
            for (int b = 1; b < 256; ++b) if (mass[b] > mass[sse_prediction]) sse_prediction = b;
            sse_used = &research->sse[research->previous_byte][sse_level(mass[sse_prediction], total)];
            total = copy_apply(sse_used, mass, total, (unsigned)sse_prediction);
        }
        int value = encode ? fgetc(source) : 0;
        if (value == EOF) die("experimental input read failed");
        uint64_t low = 0;
        if (blend) {
            /* Which byte the experts favour, and how many of them named it. */
            unsigned favourite = 0, backers = 0, node = 1;
            for (unsigned b = 1; b < 256; ++b) if (mass[b] > mass[favourite]) favourite = b;
            for (unsigned e = 0; e < HASH_EXPERTS; ++e) backers += hash_predictions[e] == (int)favourite;
            for (unsigned e = 0; e < COPY_EXPERTS; ++e) backers += predictions[e] == (int)favourite;
            backers += number_prediction == (int)favourite;
            if (backers > 3) backers = 3;
            mix_prepare(blend, mass, order);
            for (unsigned e = 0; e < HASH_EXPERTS; ++e) mix_name(blend, e, hash_predictions[e], hash_used[e]);
            for (unsigned e = 0; e < COPY_EXPERTS; ++e) mix_name(blend, HASH_EXPERTS + e, predictions[e], used[e]);
            mix_name(blend, HASH_EXPERTS + COPY_EXPERTS, number_prediction, number_used);
            for (unsigned bit = 8; bit--;) {
                unsigned agrees = (256u | favourite) >> (bit + 1) == node;
                /* Weights chosen by: the bits so far; BOA's starting context
                 * length and the experts' support; the previous byte; how far
                 * into a word we are and how much the word table knows. */
                unsigned sets[MIX_SELECTORS] = {node,
                    ((((unsigned)(first + 1) * 4 + backers) * 2 + agrees) * 8) + bit,
                    research->previous_byte << 8 | node,
                    ((research->word_length * 5 + blend->tables[3].used) * 2 + agrees) * 8 + bit};
                unsigned p = mix_predict(blend, node, bit, sets, (backers * 2 + agrees) * 8 + bit), one;
                if (refiners[0].cells) {
                    /* By the previous byte, and by the previous three. */
                    unsigned a = refine(&refiners[0], p, research->previous_byte << 8 | node);
                    unsigned b = refine(&refiners[1], p, research_hash(research->recent & 0xFFFFFF, 700 + node) >> 14);
                    p = (p + a + 2 * b + 2) / 4;
                    if (p < 1) p = 1;
                    if (p > 65535) p = 65535;
                }
                if (encode) {
                    one = (unsigned)value >> bit & 1;
                    wide_encode(&coder, one ? 0 : p, one ? p : 65536 - p, 65536);
                } else {
                    one = wide_target(&coder, 65536) < p;
                    wide_consume(&coder, one ? 0 : p, one ? p : 65536 - p);
                }
                mix_learn(blend, one);
                if (refiners[0].cells) for (unsigned r = 0; r < 2; ++r) refine_learn(&refiners[r], one);
                node = node * 2 + one;
            }
            if (!encode) {
                value = (int)(node & 255);
                if (fputc(value, output) == EOF) die("experimental output error");
            }
            for (unsigned t = 0; t < MIX_TABLES; ++t) count_update(&blend->tables[t], (unsigned)value);
        } else if (encode) {
            for (int b = 0; b < value; ++b) low += mass[b];
            wide_encode(&coder, low, mass[value], total);
        } else {
            uint64_t target = wide_target(&coder, total);
            while (value < 255 && low + mass[value] <= target) low += mass[value++];
            wide_consume(&coder, low, mass[value]);
            if (fputc(value, output) == EOF) die("experimental output error");
        }
        for (unsigned e = 0; e < HASH_EXPERTS; ++e)
            if (hash_used[e]) copy_learn(hash_used[e], hash_predictions[e] == value);
        if (sse_used) copy_learn(sse_used, sse_prediction == value);
        if (vote_used) copy_learn(vote_used, vote_prediction == value);
        for (unsigned e = 0; e < SIEVE_EXPERTS; ++e)
            if (sieve_used[e]) copy_learn(sieve_used[e], memchr(sieve_bytes[e], value, sieve_counts[e]) != NULL);
        if (number_used) copy_learn(number_used, number_prediction == value);
        if (lattice_used) copy_learn(lattice_used, (unsigned)value - '0' < 10u && (feasible >> (value - '0') & 1));
        if (numbers) number_update(numbers, (unsigned)value);
        research_update(research, (unsigned)value);
        if (blend) for (unsigned t = 0; t < MIX_TABLES; ++t) count_load(&blend->tables[t], research->counted[t]);
        for (unsigned e = 0; e < COPY_EXPERTS; ++e) {
            if (used[e]) copy_learn(used[e], predictions[e] == value);
            if (enabled) copy_advance(&mixer->experts[e], predictions[e] == value, mixer->realign, mixer->far);
        }
        uint8_t byte = value;
        crc = boa_crc_update(crc, &byte, 1);
        mixer->history[position & mixer->history_mask] = byte;
        boa_update_escape_tables(active_contexts[first], first, owners[value] == first);
        history_bytes[history_position] = byte;
        order = boa_model_update(order, owners[value], byte);
        if (history_position == history_capacity) slide_history();
    }
    crc = boa_crc_finish(crc);
    if (encode) {
        wide_finish(&coder);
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
