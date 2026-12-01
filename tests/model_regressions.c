/* Exercise model invariants without relying on unused predecessor cells being zero. */
#define BOA_COMBINED
#include "../native/encoder.c"
#include <assert.h>

static void same_file(FILE *left, FILE *right)
{
    rewind(left);
    rewind(right);
    int a, b;
    do { a = fgetc(left); b = fgetc(right); assert(a == b); } while (a != EOF);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *escape = fopen(argv[1], "wb");
    assert(escape);
    BoaRangeEncoder coder = {.output = escape, .width = 65536};
    /* Uniform order -1 escape, then a literal A after exclusions are reset. */
    range_encode(&coder, 2048, 2056, 2056);
    range_encode(&coder, 'A' * 8, ('A' + 1) * 8, 2056);
    range_finish(&coder);
    assert(!fclose(escape));

    initialize_model(1);
    const unsigned size = 350000;
    uint8_t *bytes = malloc(size);
    assert(bytes);
    uint32_t random = 580064;
    for (unsigned i = 0; i < size; ++i) {
        random ^= random << 13; random ^= random >> 17; random ^= random << 5;
        bytes[i] = random % 32 + 'A';
        if (i % 17000 < 1000) bytes[i] = 'R';
        else if (i > 20000 && i % 17000 < 4000) bytes[i] = bytes[i - 17000];
    }
    FILE *reference = tmpfile(), *poisoned = tmpfile();
    assert(reference && poisoned);
    encode_stream(reference, bytes, size, false);
    for (unsigned i = 0; i < history_capacity; ++i) match_predecessors[i] = INT32_MAX;
    encode_stream(poisoned, bytes, size, false);
    same_file(reference, poisoned);
    /* A second reset must work with stale cells and reused context pools too. */
    for (unsigned i = 0; i < history_capacity; ++i) match_predecessors[i] = -12345;
    input_file = reference;
    assert(!fseek(reference, 0, SEEK_END));
    input_remaining = ftell(reference);
    rewind(reference);
    output_file = tmpfile();
    assert(output_file);
    boa_decode_stream(1, 2, false, size, 0, 1, progress);
    assert(output_count == size);
    rewind(output_file);
    for (unsigned i = 0; i < size; ++i) assert(fgetc(output_file) == bytes[i]);
    assert(fgetc(output_file) == EOF);
    fclose(output_file); fclose(reference); fclose(poisoned); free(bytes);
    puts("Poisoned predecessor chains, resets, runs and history slides passed");
    return 0;
}
