/* Portable reconstruction of BOA's adaptive model.
 * Counters, hash arithmetic, update order and eviction order are format rules.
 * Allocation addresses and host pointer sizes are not.
 */
static void *model_calloc(size_t count, size_t size)
{
    if (size && count > SIZE_MAX / size) die("model allocation overflow");
    void *memory = calloc(count, size);
    if (!memory) die("cannot allocate model memory");
    return memory;
}

static void boa_crc_init(void)
{
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t crc = i;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? UINT32_C(0xedb88320) : 0);
        crc_table[i] = crc;
    }
}
static uint32_t boa_crc_start(void) { return UINT32_MAX; }
static uint32_t boa_crc_finish(uint32_t crc) { return ~crc; }
static uint32_t boa_crc_update(uint32_t crc, const uint8_t *bytes, size_t size)
{
    while (size--) crc = (crc >> 8) ^ crc_table[(*bytes++ ^ crc) & 255];
    return crc;
}

static unsigned boa_log_index(unsigned value)
{
    /* The recovered table is floor(log2(value)), including table[0] == 0. */
    unsigned result = 0;
    while (value >>= 1) ++result;
    return result;
}
static unsigned frequency_bucket(unsigned value, unsigned cutoff, unsigned maximum)
{
    if (value > cutoff) value = boa_log_index(value - cutoff) + cutoff + 1;
    return value < maximum ? value : maximum;
}
static void update_counts(EscapeCounts *counts, bool hit)
{
    if (hit) ++counts->hit; else ++counts->escape;
    if (counts->hit + counts->escape > 1024) {
        counts->hit = counts->hit / 2 + 1;
        counts->escape = counts->escape / 2 + 1;
    }
}
static void release_symbols(BoaContext *context)
{
    BoaSymbol *symbol = context->symbols;
    while (symbol) {
        BoaSymbol *next = symbol->next;
        symbol->next = free_symbols;
        free_symbols = symbol;
        symbol = next;
    }
    context->symbols = NULL;
}
static void unlink_hash(BoaContext *context)
{
    if (context->hash_next) context->hash_next->hash_previous_link = context->hash_previous_link;
    *context->hash_previous_link = context->hash_next;
}
static void unlink_lru(BoaContext *context)
{
    context->lru_previous->lru_next = context->lru_next;
    context->lru_next->lru_previous = context->lru_previous;
}
static void touch_context(BoaContext *context)
{
    context->lru_next = &lru_tail;
    context->lru_previous = lru_tail.lru_previous;
    lru_tail.lru_previous->lru_next = context;
    lru_tail.lru_previous = context;
}
static void evict_context(void)
{
    BoaContext *context = lru_head.lru_next;
    if (context == &lru_tail) die("model has no evictable context");
    unlink_hash(context);
    unlink_lru(context);
    release_symbols(context);
    context->lru_next = free_contexts;
    free_contexts = context;
}
static BoaContext *find_context(unsigned order, uint32_t high, uint32_t low)
{
    uint32_t mixed = high ^ low;
    unsigned bucket = (mixed + (mixed >> 13) + order) & context_hash_mask;
    BoaContext **head = &context_hash[bucket];
    for (BoaContext *context = *head; context; context = context->hash_next) {
        /* Original lookup compares history only; preserve this detail. */
        if (context->history_high != high || context->history_low != low) continue;
        if (context != *head) {
            unlink_hash(context);
            context->hash_next = *head;
            context->hash_previous_link = head;
            if (*head) (*head)->hash_previous_link = &context->hash_next;
            *head = context;
        }
        return context;
    }
    return NULL;
}
static BoaContext *boa_context_find_or_create(unsigned order, uint32_t high,
                                              uint32_t low, uint32_t position)
{
    BoaContext *context = find_context(order, high, low);
    if (context) return context;
    if (!free_contexts && contexts_used == context_capacity) evict_context();
    if (free_contexts) {
        context = free_contexts;
        free_contexts = context->lru_next;
    } else context = &context_pool[contexts_used++];
    *context = (BoaContext){.order_index = order, .history_high = high,
        .history_low = low, .reference_position = position, .maximum_frequency = 1};
    uint32_t mixed = high ^ low;
    BoaContext **head = &context_hash[(mixed + (mixed >> 13) + order) & context_hash_mask];
    context->hash_next = *head;
    context->hash_previous_link = head;
    if (*head) (*head)->hash_previous_link = &context->hash_next;
    *head = context;
    touch_context(context);
    return context;
}

static void rescale_context(BoaContext *context, bool keep_symbols)
{
    context->escape_weight = (context->escape_weight >> 1) + 1;
    context->maximum_frequency = 1;
    context->total_frequency = 0;
    BoaSymbol **link = &context->symbols;
    while (*link) {
        BoaSymbol *symbol = *link;
        symbol->frequency >>= 1;
        if (!symbol->frequency && keep_symbols) symbol->frequency = 1;
        if (!symbol->frequency) {
            --context->distinct_symbols;
            *link = symbol->next;
            symbol->next = free_symbols;
            free_symbols = symbol;
        } else {
            context->total_frequency += symbol->frequency;
            if (context->maximum_frequency < symbol->frequency)
                context->maximum_frequency = symbol->frequency;
            link = &symbol->next;
        }
    }
}
static void boa_add_symbol(BoaContext *context, uint32_t value, uint32_t position)
{
    while (!free_symbols && symbols_used == symbol_capacity) evict_context();
    BoaSymbol *symbol;
    if (free_symbols) { symbol = free_symbols; free_symbols = symbol->next; }
    else symbol = &symbol_pool[symbols_used++];
    if (context->total_frequency * 8u + 8 > 14000) rescale_context(context, false);
    *symbol = (BoaSymbol){.next = context->symbols, .frequency = 1, .symbol = value};
    context->symbols = symbol;
    ++context->total_frequency;
    ++context->distinct_symbols;
    if (++context->escape_weight > 250) context->escape_weight = 250;
    if (context->order_index < 5)
        boa_context_find_or_create(context->order_index + 1,
            (context->history_high << 8) | (context->history_low >> 24),
            (context->history_low << 8) | value, position);
}
static void boa_increment_symbol(BoaContext *context, BoaSymbol *symbol)
{
    if (symbol->frequency == 1 && --context->escape_weight == 0) context->escape_weight = 1;
    ++symbol->frequency;
    ++context->total_frequency;
    if (context->maximum_frequency < symbol->frequency) context->maximum_frequency = symbol->frequency;
    if (context->total_frequency * 8u > 13999 || symbol->frequency == 255)
        rescale_context(context, false);
}

static void boa_singleton_weights(BoaContext *context, unsigned frequency,
                                  unsigned *hit, int *escape)
{
    unsigned order = context->order_index;
    EscapeCounts counts;
    if (frequency < 2) {
        counts = order == 5 ? singleton_previous[history_bytes[(int64_t)history_position - 1]]
                            : singleton_order[order][1];
    } else counts = singleton_frequency[frequency_bucket(frequency, 7, 12)];
    BoaContext *parent = active_contexts[(int)order - 1];
    if (frequency == 1 && order > 1 && order != 5) {
        unsigned distinct = parent ? parent->distinct_symbols : 6;
        counts = singleton_parent[order][distinct < 6 ? distinct : 5];
    }
    if (frequency >= 2 && frequency <= 4 && order > 1)
        counts = small_parent[frequency][parent->distinct_symbols < 5 ? parent->distinct_symbols : 4];
    if (counts.hit + counts.escape < frequency) { counts.hit += frequency; ++counts.escape; }
    if (match_length > 5) counts.hit = (match_length - 1) * counts.hit / 4;
    while (counts.hit + counts.escape > 4096) { counts.hit >>= 2; counts.escape >>= 2; }
    *hit = counts.hit ? counts.hit : 1;
    *escape = counts.escape ? counts.escape : 1;
}
static unsigned boa_escape_weight(BoaContext *context)
{
    int order = context->order_index;
    unsigned distinct = context->distinct_symbols, total = context->total_frequency;
    if (order < 1) return context->escape_weight * 8u;
    EscapeCounts counts;
    if (distinct == 2)
        counts = total == 2 ? two_order[order] : two_frequency[frequency_bucket(total, 5, 12)];
    else if (distinct == 3)
        counts = total == 3 ? three_order[order] : three_frequency[frequency_bucket(total, 5, 12)];
    else counts = distinct_frequency[frequency_bucket(distinct, 3, 8)]
                                    [frequency_bucket(total - distinct, 1, 12)];
    if (distinct == total && total < 7) counts = all_unique[order][total];
    unsigned prior = total / (distinct + 1);
    if (counts.hit + counts.escape < prior) { counts.hit += prior; ++counts.escape; }
    if (!counts.hit) counts.hit = 1;
    if (!counts.escape) counts.escape = 1;
    unsigned weight = counts.escape * 8 * total / counts.hit;
    return weight < 8 ? 8 : weight > 2000 ? 2000 : weight;
}
static void boa_update_escape_tables(BoaContext *context, int order, bool hit)
{
    if (match_length > 12) return;
    unsigned distinct = context->distinct_symbols, total = context->total_frequency;
    if (order == 5) {
        unsigned previous = history_bytes[(int64_t)history_position - 1];
        if (total == 1) update_counts(&singleton_previous[previous], hit);
        if (total == 2) update_counts(&double_previous[previous], hit);
    }
    if (distinct == 1) {
        unsigned bucket = frequency_bucket(total, 7, 12);
        update_counts(&singleton_frequency[bucket], hit);
        update_counts(&singleton_order[order][bucket], hit);
    }
    if (order > 1) {
        unsigned parent = active_contexts[order - 1]->distinct_symbols;
        if (total == 1) update_counts(&singleton_parent[order][parent < 6 ? parent : 5], hit);
        if (distinct == 1 && total < 5) update_counts(&small_parent[total][parent < 5 ? parent : 4], hit);
    }
    if (distinct == 2)
        update_counts(total == 2 ? &two_order[order] : &two_frequency[frequency_bucket(total, 5, 12)], hit);
    if (distinct == 3)
        update_counts(total == 3 ? &three_order[order] : &three_frequency[frequency_bucket(total, 5, 12)], hit);
    if (distinct > 3) {
        if (order < 1) return;
        update_counts(&distinct_frequency[frequency_bucket(distinct, 3, 8)]
                                        [frequency_bucket(total - distinct, 1, 12)], hit);
    }
    if (order > 0 && distinct == total && distinct < 7) update_counts(&all_unique[order][total], hit);
}

static void initialize_model(unsigned memory)
{
    if (memory < 1 || memory > 8192) die("memory must be 1..8192 MiB");
    if (sizeof(void *) == 4 && memory > 1024) die("memory above 1024 MiB requires a 64-bit build");
    /* The legacy budget determines node COUNTS, not host allocation bytes.
     * For extended archives, fixed 64-bit costs make counts identical on both
     * architectures and keep the model allocation within the selected budget. */
    uint64_t budget = (uint64_t)memory * 1048576 - 500000;
    uint64_t history = (budget / 48) & ~UINT64_C(15);
    if (budget > 7000000) history *= 2;
    history_capacity = history;
    history_half_size = history_capacity / 2;
    uint64_t node_cost = memory <= 15 ? 68 : 112; /* 44+3*8 or 64+3*16 */
    context_capacity = (budget - history * 5) / node_cost - 1;
    size_t buckets = 16384;
    if (memory > 15) {
        /* Keep lookup chains short as the model grows. Charge eight bytes per
         * bucket on BOTH ABIs; the base table is covered by the fixed reserve. */
        while (buckets < (context_capacity + 7) / 8) buckets *= 2;
        context_capacity = (budget - history * 5 - (buckets - 16384) * 8) / node_cost - 1;
    }
    context_hash_mask = buckets - 1;
    context_hash = model_calloc(buckets, sizeof(*context_hash));
    symbol_capacity = context_capacity * 3;
    _Static_assert(sizeof(BoaContext) <= 64 && sizeof(BoaSymbol) <= 16, "model budget layout");
    history_bytes = (uint8_t *)model_calloc(history_capacity + 265, 1) + 8;
    match_predecessors = model_calloc(history_capacity, sizeof(*match_predecessors));
    context_pool = model_calloc(context_capacity, sizeof(*context_pool));
    symbol_pool = model_calloc(symbol_capacity, sizeof(*symbol_pool));
    /* Pools are committed on demand; no multi-GB initialization walk. */
    lru_head.lru_next = &lru_tail;
    lru_tail.lru_previous = &lru_head;
    active_contexts[-1] = &uniform_context;
    active_contexts[0] = &root_context;
    boa_crc_init();
}
static void boa_model_reset(void)
{
    for (unsigned i = 0; i < 256; ++i) {
        uniform_symbols[i] = (BoaSymbol){.next = i < 255 ? &uniform_symbols[i + 1] : NULL,
                                        .frequency = 1, .symbol = i};
        excluded_at[i] = UINT32_MAX;
    }
    uniform_context = (BoaContext){.symbols = uniform_symbols, .order_index = -1,
        .distinct_symbols = 256, .total_frequency = 256, .escape_weight = 1};
    release_symbols(&root_context);
    root_context = (BoaContext){.reference_position = UINT32_MAX};
    while (lru_head.lru_next != &lru_tail) evict_context();
#define CLEAR(table) memset(table, 0, sizeof(table))
    CLEAR(singleton_frequency); CLEAR(singleton_order); CLEAR(singleton_previous);
    CLEAR(double_previous); CLEAR(singleton_parent); CLEAR(small_parent);
    CLEAR(two_frequency); CLEAR(three_frequency); CLEAR(two_order); CLEAR(three_order);
    CLEAR(distinct_frequency); CLEAR(all_unique); CLEAR(match_hash_heads);
#undef CLEAR
    /* Resetting match_hash_heads makes every old predecessor chain unreachable.
     * boa_model_update writes a slot before publishing its position as a head;
     * history sliding preserves those links. Unlinked slots need not be cleared. */
    for (unsigned i = 0; i < 10; ++i) run_length_counts[i] = match_length_counts[i] = 1;
    run_length_counts[10] = match_length_counts[10] = 10;
    history_position = model_generation = history_base = match_length = 0;
}
static void boa_solid_rescale(void)
{
    for (BoaContext *context = lru_head.lru_next; context != &lru_tail; context = context->lru_next)
        while (context->maximum_frequency > 32) rescale_context(context, true);
    while (root_context.maximum_frequency > 32) rescale_context(&root_context, true);
}
static void boa_match_search(void)
{
    int32_t tail = history_position - 1;
    uint32_t candidate = match_hash_heads[((history_low >> 13) ^ history_low) & 16383];
    match_length = 0;
    for (unsigned tries = 0; tries < 32 && (int32_t)candidate > 0; ++tries) {
        unsigned length = 0, maximum = candidate < 128 ? candidate : 128;
        /* A shorter candidate cannot improve the current match. The recovered
         * fast rejection probe read before the history buffer in this case. */
        if (maximum <= match_length) {
            candidate = match_predecessors[candidate];
            continue;
        }
        /* Signed offsets intentionally reach the eight-byte zero prefix. */
        if (history_bytes[(int64_t)candidate - match_length] == history_bytes[(int64_t)tail - match_length]) {
            if (history_bytes[candidate] == history_bytes[tail]) {
                do {
                    if (length >= maximum) break;
                    ++length;
                } while (history_bytes[candidate - length] == history_bytes[(int64_t)tail - length]);
            }
            if (length > match_length) {
                match_position = candidate + 1;
                match_symbol = history_bytes[match_position];
                match_length = length;
                if (length == maximum) return;
            }
        }
        candidate = match_predecessors[candidate];
    }
}
static int boa_model_update(int order, int selected, uint32_t value)
{
    for (int i = selected < 0 ? 0 : selected; i <= order; ++i) {
        BoaContext *context = active_contexts[i];
        BoaSymbol *symbol = context->symbols;
        while (symbol && symbol->symbol != value) symbol = symbol->next;
        if (!symbol) boa_add_symbol(context, value, model_generation + 1);
        else { boa_increment_symbol(context, symbol); selected = i; }
    }
    if (selected != 5) ++selected;
    history_high = (history_high << 8) | (history_low >> 24);
    history_low = (history_low << 8) | value;
    ++history_position;
    ++model_generation;
    if (!match_length || match_symbol != value) boa_match_search();
    else {
        match_symbol = history_bytes[++match_position];
        if (++match_length > 33) match_length = 33;
    }
    unsigned bucket = ((history_low >> 13) ^ history_low) & 16383;
    match_predecessors[history_position - 1] = match_hash_heads[bucket];
    match_hash_heads[bucket] = history_position - 1;
    ++stream_position;
    return selected;
}
static void boa_prepare_contexts(int order)
{
    /* The six orders use 0,1,2,3,4,5 bytes of history. */
    static const uint32_t high_mask[6] = {0, 0, 0, 0, 0, 0xff};
    static const uint32_t low_mask[6] = {0, 0xff, 0xffff, 0xffffff, UINT32_MAX, UINT32_MAX};
    for (; order > 0; --order) {
        uint32_t high = history_high & high_mask[order], low = history_low & low_mask[order];
        BoaContext *context = find_context(order, high, low);
        if (!context) context = boa_context_find_or_create(order, high, low, model_generation);
        else {
            unlink_lru(context);
            touch_context(context);
            if (!context->symbols) {
                uint32_t position = context->reference_position;
                if (position - history_base < history_position) {
                    if (position < history_base) context->reference_position = model_generation;
                    else boa_add_symbol(context, history_bytes[position - history_base], position + 1);
                }
            }
        }
        active_contexts[order] = context;
    }
}
static unsigned symbol_weight(const BoaContext *context, const BoaSymbol *symbol)
{
    unsigned weight = symbol->frequency * 8u;
    if (symbol->symbol == match_symbol && match_length > 5) {
        weight = (match_length - 1) * weight / 4;
        unsigned other = (context->total_frequency - symbol->frequency) * 8u;
        if (other + weight > 14000) weight = 14000 - other;
    }
    return weight;
}
static bool decode_context(BoaContext *context, uint32_t *value)
{
    if (context->distinct_symbols == 1) {
        BoaSymbol *symbol = context->symbols;
        if (excluded_at[symbol->symbol] == model_generation) return false;
        unsigned hit; int escape;
        boa_singleton_weights(context, symbol->frequency, &hit, &escape);
        unsigned total = hit + escape;
        if (boa_range_target(total) < hit) {
            boa_range_update(0, hit, total); *value = symbol->symbol; return true;
        }
        boa_range_update(hit, total, total);
        excluded_at[symbol->symbol] = model_generation;
        return false;
    }
    unsigned total = 0;
    for (BoaSymbol *symbol = context->symbols; symbol; symbol = symbol->next)
        if (excluded_at[symbol->symbol] != model_generation) total += symbol_weight(context, symbol);
    if (!total) return false;
    unsigned escape = boa_escape_weight(context), target = boa_range_target(total + escape);
    if (target < total) {
        unsigned low = 0;
        for (BoaSymbol *symbol = context->symbols; symbol; symbol = symbol->next) {
            if (excluded_at[symbol->symbol] == model_generation) continue;
            unsigned weight = symbol_weight(context, symbol);
            if (target < low + weight) {
                boa_range_update(low, low + weight, total + escape);
                *value = symbol->symbol; return true;
            }
            low += weight;
        }
        die("invalid context interval");
    }
    boa_range_update(total, total + escape, total + escape);
    for (BoaSymbol *symbol = context->symbols; symbol; symbol = symbol->next)
        excluded_at[symbol->symbol] = model_generation;
    return false;
}
static int boa_decode_symbol(int order, uint32_t *value)
{
    boa_prepare_contexts(order);
    unsigned scores[6] = {0};
    for (int i = 1; i <= order; ++i) {
        BoaContext *context = active_contexts[i];
        unsigned total = 8u * (context->total_frequency + context->escape_weight);
        if (total) scores[i] = ((context->maximum_frequency << 11) / total) * (i + 8);
    }
    int selected = order;
    bool first = true;
    for (;;) {
        for (int candidate = selected - 1; candidate > 0; --candidate) {
            BoaContext *context = active_contexts[selected];
            bool diverse = context->distinct_symbols > 4 &&
                context->total_frequency * 4 <= context->distinct_symbols * 5;
            if (scores[selected] < scores[candidate] || diverse) selected = candidate;
        }
        BoaContext *context = active_contexts[selected];
        bool hit = decode_context(context, value);
        if (first) { boa_update_escape_tables(context, selected, hit); first = false; }
        if (hit) break;
        if (--selected < -1) die("decoded symbol excluded from every context");
    }
    history_bytes[history_position] = *value;
    return boa_model_update(order, selected, *value);
}
static void refresh_history_hash(void)
{
    const uint8_t *tail = history_bytes + history_position - 8;
    history_high = history_low = 0;
    for (unsigned i = 0; i < 4; ++i) {
        history_high = (history_high << 8) | tail[i];
        history_low = (history_low << 8) | tail[i + 4];
    }
}
static void slide_history(void)
{
    unsigned half = history_half_size;
    memmove(history_bytes, history_bytes + half, half);
    history_base += half; history_position -= half;
    for (unsigned i = 0; i < history_position; ++i) {
        int position = match_predecessors[half + i] - half;
        match_predecessors[i] = position > 0 ? position : 0;
    }
    for (unsigned i = 0; i < 16384; ++i) {
        int position = match_hash_heads[i] - half;
        match_hash_heads[i] = position > 0 ? position : 0;
    }
    match_length = 0;
}
static unsigned decode_length(uint32_t *counts)
{
    static const unsigned bases[10] = {0, 1, 2, 4, 8, 16, 32, 64, 128, 256};
    static const unsigned widths[10] = {1, 1, 2, 4, 8, 16, 32, 64, 128, 1};
    unsigned target = boa_range_target(counts[10]), group = 0, low = 0;
    while (group < 9 && target >= low + counts[group]) low += counts[group++];
    boa_range_update(low, low + counts[group], counts[10]);
    unsigned length = bases[group];
    if (widths[group] > 1) {
        unsigned residual = boa_range_target(widths[group]);
        boa_range_update(residual, residual + 1, widths[group]);
        length += residual;
    }
    ++counts[group];
    if (++counts[10] > 256) {
        counts[10] = 0;
        for (unsigned i = 0; i < 10; ++i) {
            counts[i] = (counts[i] + 1) / 2;
            counts[10] += counts[i];
        }
    }
    return length;
}
static uint32_t inverse_transform_write(uint32_t crc, const uint8_t *bytes,
                                        unsigned size, int filter, int stride)
{
    /* Transform boundaries are part of the original format: 32768-byte chunks
     * within each model-history block, not arbitrary I/O buffer boundaries.
     * Raw/batch decoding historically ignores nonpositive filter/stride values.
     * Keep them signed; unsigned conversion can wrap channel indices. */
    do {
        uint8_t decoded[32768], shuffled[32768];
        unsigned count = size < sizeof(decoded) ? size : sizeof(decoded);
        memcpy(decoded, bytes, count);
        if (stride > 1) {
            memcpy(shuffled, decoded, count);
            unsigned source = 0;
            for (unsigned channel = 0; channel < count && channel < (unsigned)stride; ++channel)
                for (unsigned i = channel; i < count; i += stride) decoded[i] = shuffled[source++];
        }
        if (filter > 0)
            for (unsigned channel = 0; channel < count && channel < (unsigned)filter; ++channel)
                for (unsigned i = filter + channel; i < count; i += filter)
                    decoded[i] += decoded[i - filter];
        if (fwrite(decoded, 1, count, output_file) != count) die("output error");
        output_count += count;
        crc = boa_crc_update(crc, decoded, count);
        bytes += count; size -= count;
    } while (size);
    return crc;
}
static void boa_decode_stream(unsigned unused_input, unsigned unused_output, bool continuation,
                               unsigned size, int filter, int stride,
                               void (*notify)(int, int))
{
    (void)unused_input; (void)unused_output;
    boa_range_init();
    if (continuation && model_generation) boa_solid_rescale(); else boa_model_reset();
    history_high = history_low = stream_position = match_length = 0;
    unsigned repeated = 0, previous = 0, order = 0;
    bool force_symbol = true;
    decoded_crc = boa_crc_start();
    do {
        unsigned begin = history_position;
        unsigned limit = history_position + (size - stream_position);
        if (limit > history_capacity) limit = history_capacity;
        for (unsigned i = 0; i < 256; ++i) excluded_at[i] = model_generation - 1;
        while (history_position < limit) {
            if (!force_symbol && (repeated >= 21 || match_length >= 33)) {
                bool run = repeated >= 21;
                unsigned length = decode_length(run ? run_length_counts : match_length_counts);
                if (length > limit - history_position) die("match exceeds member or history boundary");
                for (unsigned i = 0; i < length; ++i)
                    history_bytes[history_position + i] = run ? previous : history_bytes[match_position + i];
                history_position += length; stream_position += length; model_generation += length;
                if (length < 256) {
                    excluded_at[run ? previous : history_bytes[match_position + length]] = model_generation;
                    force_symbol = true;
                }
                if (run) repeated = length < 256 ? 0 : length;
                else order = 5;
                match_length = 0;
                refresh_history_hash();
            } else {
                uint32_t value;
                order = boa_decode_symbol(order, &value);
                force_symbol = false;
                repeated = value == previous ? repeated + 1 : 1;
                previous = value;
            }
        }
        decoded_crc = inverse_transform_write(decoded_crc, history_bytes + begin, limit - begin, filter, stride);
        if (limit < history_capacity) break;
        slide_history();
    } while (stream_position < size);
    notify(stream_position, size);
    decoded_crc = boa_crc_finish(decoded_crc);
}
