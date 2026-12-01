#ifndef BOA_CODEC_RUNTIME_INCLUDED
#define BOA_CODEC_RUNTIME_INCLUDED
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <limits.h>
#include "model_layout.h"
#include "model_state.h"
typedef uint32_t uint;
typedef uint8_t byte;
static FILE *input_file, *output_file;
static unsigned long input_remaining;
static uint64_t output_count;
static void die(const char *message) { fprintf(stderr, "%s\n", message); exit(1); }
static void progress(int done, int total) { (void)done; (void)total; }

/* Preserve BOA's 16-bit range arithmetic exactly on either host architecture. */
static uint32_t range_input, range_bit_index, range_width, range_code;
static uint32_t next_range_byte(void)
{
    if (!input_remaining) return UINT32_MAX;
    --input_remaining;
    return fgetc(input_file);
}
static uint32_t arithmetic_bit(void)
{
    uint32_t bit = (range_input >> range_bit_index) & 1;
    if (range_bit_index-- == 0) { range_input = next_range_byte(); range_bit_index = 7; }
    return bit;
}
static void boa_range_init(void)
{
    range_bit_index = 7; range_input = next_range_byte();
    range_width = 65536; range_code = 0;
    for (int i = 0; i < 16; ++i) range_code = range_code * 2 + arithmetic_bit();
}
static uint32_t boa_range_target(uint32_t total)
{
    if (!total || total > 16384) die("invalid arithmetic total");
    return ((range_code + 1) * total - 1) / range_width;
}
static void boa_range_update(uint32_t low, uint32_t high, uint32_t total)
{
    if (!total || total > 16384 || low >= high || high > total) die("invalid interval");
    uint32_t offset = low * range_width / total;
    uint32_t code = range_code - offset;
    uint32_t width = high * range_width / total - offset;
    if (!width) die("empty interval");
    while (width <= 32768) { width *= 2; code = code * 2 + arithmetic_bit(); }
    range_width = width; range_code = code & 65535;
}
#include "archive_header.h"
#include "portable_model.c"
#endif
