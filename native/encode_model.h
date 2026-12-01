/* Encoding decisions paired with the recovered decoder's probability model.
 * Context construction, adaptive escapes, LRU eviction and updates are shared.
 */
static unsigned symbol_weight(const BoaContext *context, const BoaSymbol *symbol)
{
    unsigned weight = symbol->frequency * 8;
    if (symbol->symbol == match_symbol && match_length > 5) {
        weight = (match_length - 1) * weight / 4;
        unsigned other_weight = (context->total_frequency - symbol->frequency) * 8;
        if (other_weight + weight > 14000)
            weight = 14000 - other_weight;
    }
    return weight;
}

static bool encode_context(BoaRangeEncoder *coder, BoaContext *context, uint8_t byte)
{
    if (context->distinct_symbols == 1) {
        BoaSymbol *symbol = context->symbols;
        if (excluded_at[symbol->symbol] == model_generation)
            return false;
        unsigned hit_weight;
        int escape_weight;
        boa_singleton_weights((int)context, symbol->frequency, &hit_weight, &escape_weight);
        unsigned total = hit_weight + escape_weight;
        if (byte == symbol->symbol) {
            range_encode(coder, 0, hit_weight, total);
            return true;
        }
        range_encode(coder, hit_weight, total, total);
        excluded_at[symbol->symbol] = model_generation;
        return false;
    }

    unsigned total = 0, selected_low = 0, selected_weight = 0;
    for (BoaSymbol *symbol = context->symbols; symbol; symbol = symbol->next) {
        if (excluded_at[symbol->symbol] == model_generation)
            continue;
        unsigned weight = symbol_weight(context, symbol);
        if (symbol->symbol == byte) {
            selected_low = total;
            selected_weight = weight;
        }
        total += weight;
    }
    if (!total)
        return false;
    unsigned escape_weight = boa_escape_weight((int)context);
    if (selected_weight) {
        range_encode(coder, selected_low, selected_low + selected_weight,
                     total + escape_weight);
        return true;
    }
    range_encode(coder, total, total + escape_weight, total + escape_weight);
    for (BoaSymbol *symbol = context->symbols; symbol; symbol = symbol->next)
        excluded_at[symbol->symbol] = model_generation;
    return false;
}

static int encode_symbol(BoaRangeEncoder *coder, int order, uint8_t byte)
{
    first_escape_decision = 1;
    boa_prepare_contexts(order);
    unsigned scores[6] = {0};
    for (int i = 1; i <= order; ++i) {
        BoaContext *context = active_contexts[i];
        unsigned total = 8 * (context->total_frequency + context->escape_weight);
        if (total)
            scores[i] = ((context->maximum_frequency << 11) / total) * (i + 8);
    }

    int selected = order;
    for (;;) {
        for (int candidate = selected - 1; candidate > 0; --candidate) {
            BoaContext *context = active_contexts[selected];
            bool diverse = context->distinct_symbols > 4 &&
                context->total_frequency * 4 <= context->distinct_symbols * 5;
            if (scores[selected] < scores[candidate] || diverse)
                selected = candidate;
        }
        BoaContext *context = active_contexts[selected];
        context_succeeded = encode_context(coder, context, byte);
        if (first_escape_decision) {
            boa_update_escape_tables((int)context, selected, context_succeeded);
            first_escape_decision = 0;
        }
        if (context_succeeded)
            break;
        if (--selected < -1)
            die("input symbol excluded from all contexts");
    }
    history_bytes[history_position] = byte;
    return boa_model_update(order, selected, byte);
}

static void encode_length(BoaRangeEncoder *coder, uint32_t *counts, unsigned length)
{
    /* Classes cover 0, 1, 2..3, 4..7, ..., 128..255, and 256. */
    static const unsigned bases[10] = {0, 1, 2, 4, 8, 16, 32, 64, 128, 256};
    static const unsigned widths[10] = {1, 1, 2, 4, 8, 16, 32, 64, 128, 1};
    if (length > 256)
        die("invalid match length");
    unsigned group = 0, low = 0;
    while (group < 9 && length >= bases[group + 1])
        low += counts[group++];
    range_encode(coder, low, low + counts[group], counts[10]);
    if (widths[group] > 1) {
        unsigned residual = length - bases[group];
        range_encode(coder, residual, residual + 1, widths[group]);
    }
    ++counts[group];
    if (++counts[10] > 256) {
        counts[10] = 0;
        for (unsigned i = 0; i < 10; ++i) {
            counts[i] = (counts[i] + 1) / 2;
            counts[10] += counts[i];
        }
    }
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
    history_base += half;
    history_position -= half;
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

static void encode_stream(FILE *output, const uint8_t *input, unsigned size, bool continuation)
{
    BoaRangeEncoder coder = {.output = output, .width = 65536};
    if (continuation && model_generation)
        boa_solid_rescale();
    else
        boa_model_reset();
    history_high = history_low = stream_position = match_length = 0;
    int order = 0;
    unsigned repeated = 0;
    uint8_t previous = 0;
    bool force_symbol = true;

    while (stream_position < size) {
        unsigned limit = history_position + (size - stream_position);
        if (limit > history_capacity)
            limit = history_capacity;
        for (unsigned i = 0; i < 256; ++i)
            excluded_at[i] = model_generation - 1;

        while (history_position < limit) {
            if (!force_symbol && (repeated >= 21 || match_length >= 33)) {
                bool run = repeated >= 21;
                unsigned length = 0, available = limit - history_position;
                if (available > 256)
                    available = 256;
                while (length < available) {
                    uint8_t predicted;
                    if (run)
                        predicted = previous;
                    else if (match_position + length < history_position)
                        predicted = history_bytes[match_position + length];
                    else
                        predicted = input[stream_position + match_position + length - history_position];
                    if (input[stream_position + length] != predicted)
                        break;
                    ++length;
                }
                encode_length(&coder, run ? run_length_counts : match_length_counts, length);
                memcpy(history_bytes + history_position, input + stream_position, length);
                history_position += length;
                stream_position += length;
                model_generation += length;
                if (length < 256) {
                    unsigned excluded = run ? previous : history_bytes[match_position + length];
                    excluded_at[excluded] = model_generation;
                    force_symbol = true;
                }
                if (run)
                    repeated = length < 256 ? 0 : length;
                else
                    order = 5;
                match_length = 0;
                refresh_history_hash();
            } else {
                uint8_t byte = input[stream_position];
                order = encode_symbol(&coder, order, byte);
                force_symbol = false;
                repeated = byte == previous ? repeated + 1 : 1;
                previous = byte;
            }
        }
        if (limit == history_capacity)
            slide_history();
    }
    range_finish(&coder);
}
