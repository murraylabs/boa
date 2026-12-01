/* BOA's 16-bit arithmetic coder (reconstructed from 0x9e88 / 0xa128).
 * A delayed zero followed by ones is held until a carry can no longer alter it.
 * This is not the usual E1/E2/E3 coder: its interval width controls rescaling.
 */
typedef struct {
    FILE *output;
    uint32_t low;
    uint32_t width;
    uint32_t pending_bits;
    unsigned byte;
    unsigned bits_used;
} BoaRangeEncoder;

static void range_put_bit(BoaRangeEncoder *coder, unsigned bit)
{
    coder->byte = (coder->byte << 1) | bit;
    if (++coder->bits_used == 8) {
        if (fputc(coder->byte, coder->output) == EOF)
            die("cannot write compressed stream");
        coder->byte = 0;
        coder->bits_used = 0;
    }
}

static void range_resolve_pending(BoaRangeEncoder *coder, unsigned carry)
{
    if (!coder->pending_bits)
        return;
    range_put_bit(coder, carry);
    while (--coder->pending_bits)
        range_put_bit(coder, !carry);
}

static void range_encode(BoaRangeEncoder *coder, uint32_t low,
                         uint32_t high, uint32_t total)
{
    if (!total || total > 16384 || low >= high || high > total)
        die("invalid encoder probability interval");
    uint32_t offset = low * coder->width / total;
    coder->low += offset;
    coder->width = high * coder->width / total - offset;
    if (!coder->width)
        die("empty encoder probability interval");

    if (coder->low & 65536) {
        coder->low ^= 65536;
        if (!coder->pending_bits)
            die("arithmetic carry without pending bits");
        range_resolve_pending(coder, 1);
    }
    while (coder->width <= 32768) {
        if (coder->low < 32768) {
            range_resolve_pending(coder, 0);
            coder->pending_bits = 1;
        } else {
            if (coder->pending_bits)
                ++coder->pending_bits;
            else
                range_put_bit(coder, 1);
            coder->low -= 32768;
        }
        coder->low *= 2;
        coder->width *= 2;
    }
    coder->low &= 65535;
}

static void range_finish(BoaRangeEncoder *coder)
{
    range_resolve_pending(coder, 0);
    for (unsigned mask = 32768; mask; mask >>= 1)
        range_put_bit(coder, !!(coder->low & mask));
    if (coder->bits_used) {
        coder->byte <<= 8 - coder->bits_used;
        if (fputc(coder->byte, coder->output) == EOF)
            die("cannot finish compressed stream");
    }
}
