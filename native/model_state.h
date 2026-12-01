#ifndef BOA_MODEL_STATE_H
#define BOA_MODEL_STATE_H
/* All adaptive state is learned from the current stream. No trained weights. */
static uint32_t model_generation, match_position, match_symbol, match_length;
static uint32_t history_capacity, stream_position, history_base, history_position;
static uint32_t history_half_size, history_high, history_low, decoded_crc;
static uint8_t *history_bytes;
static int32_t *match_predecessors;
static int32_t match_hash_heads[16384];
static uint32_t excluded_at[256], run_length_counts[11], match_length_counts[11];
static BoaContext *context_slots[7];
/* Slot zero represents order -1. */
static BoaContext **active_contexts = context_slots + 1;
static unsigned context_succeeded, first_escape_decision;
static BoaContext uniform_context, root_context, lru_head, lru_tail;
static BoaSymbol uniform_symbols[256];
static BoaContext **context_hash, *context_pool, *free_contexts;
static uint32_t context_hash_mask;
static BoaSymbol *symbol_pool, *free_symbols;
static size_t context_capacity, symbol_capacity, contexts_used, symbols_used;

typedef struct { uint32_t hit, escape; } EscapeCounts;
static EscapeCounts singleton_frequency[13], singleton_order[6][13];
static EscapeCounts singleton_previous[256], double_previous[256];
static EscapeCounts singleton_parent[6][6], small_parent[5][5];
static EscapeCounts two_frequency[13], three_frequency[13];
static EscapeCounts two_order[6], three_order[6], distinct_frequency[9][13];
static EscapeCounts all_unique[6][7];
static uint32_t crc_table[256];
#endif
