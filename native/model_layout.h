#ifndef BOA_MODEL_LAYOUT_H
#define BOA_MODEL_LAYOUT_H
#include <stddef.h>
#include <stdint.h>

/* Host pointers are never serialized. Model counters keep their original width. */
typedef struct BoaSymbol {
    struct BoaSymbol *next;
    uint16_t frequency;
    uint8_t symbol;
} BoaSymbol;

typedef struct BoaContext {
    struct BoaContext *hash_next;
    struct BoaContext **hash_previous_link;
    struct BoaContext *lru_next;
    struct BoaContext *lru_previous;
    uint32_t history_high, history_low;
    BoaSymbol *symbols;
    int8_t order_index;
    uint32_t reference_position;
    uint16_t total_frequency, distinct_symbols;
    uint16_t escape_weight, maximum_frequency;
} BoaContext;
#endif
