/* Recovered layouts. The reconstruction uses exact-address views while these
 * declarations document field meanings and enforce the 32-bit ABI. */
#include <stddef.h>
#include <stdint.h>
typedef struct BoaSymbol {
    struct BoaSymbol *next;
    uint16_t frequency;
    uint8_t symbol;
    uint8_t padding;
} BoaSymbol;
typedef struct BoaContext {
    struct BoaContext *hash_next;
    struct BoaContext **hash_previous_link;
    struct BoaContext *lru_next;
    struct BoaContext *lru_previous;
    uint32_t history_high;
    uint32_t history_low;
    BoaSymbol *symbols;
    uint8_t order_index;
    uint8_t padding[3];
    uint32_t reference_position;
    uint16_t total_frequency;
    uint16_t distinct_symbols;
    uint16_t escape_weight;
    uint16_t maximum_frequency;
} BoaContext;
_Static_assert(sizeof(void*)==4,"BOA reconstruction requires a 32-bit build");
_Static_assert(sizeof(BoaSymbol)==8,"symbol layout");
_Static_assert(sizeof(BoaContext)==44,"context layout");
_Static_assert(offsetof(BoaContext,total_frequency)==0x24,"count offset");
_Static_assert(offsetof(BoaContext,maximum_frequency)==0x2a,"maximum offset");
