#ifndef BOA_ARCHIVE_HEADER_H
#define BOA_ARCHIVE_HEADER_H
/* Version 0x3a: original header with a one-byte 1..15 MiB setting.
 * Version 0x3b: experimental header with a little-endian uint32 MiB budget.
 * Extended archives use deterministic node counts independent of host ABI.
 */
static unsigned read_archive_header(FILE *file, bool *solid)
{
    uint8_t header[6];
    if (fread(header, 1, sizeof(header), file) != sizeof(header)) die("truncated archive header");
    if (memcmp(header, "BOA\0", 4) || (header[4] != 0x3a && header[4] != 0x3b))
        die("unsupported BOA archive version");
    *solid = header[5] != 0;
    unsigned memory;
    if (header[4] == 0x3a) {
        int byte = fgetc(file);
        if (byte < 1 || byte > 15) die("invalid legacy archive memory setting");
        memory = byte;
    } else {
        uint8_t bytes[4];
        if (fread(bytes, 1, 4, file) != 4) die("truncated extended memory setting");
        memory = (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
                 (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
        if (header[5] > 1 || memory < 16 || memory > 8192) die("invalid extended archive settings");
    }
    return memory;
}
static void write_archive_header(FILE *file, bool solid, unsigned memory)
{
    uint8_t header[10] = {'B', 'O', 'A', 0, memory <= 15 ? 0x3a : 0x3b, solid,
        memory, memory >> 8, memory >> 16, memory >> 24};
    size_t size = memory <= 15 ? 7 : 10;
    if (fwrite(header, 1, size, file) != size) die("cannot write archive header");
}
static unsigned parse_model_memory(const char *text)
{
    /* Avoid sign handling and silent strtoul overflow; settings are small integers. */
    unsigned value = 0;
    if (!*text) die("memory must be 1..8192 MiB");
    for (; *text; ++text) {
        if (*text < '0' || *text > '9' || value > 8192 / 10) die("memory must be 1..8192 MiB");
        value = value * 10 + (*text - '0');
    }
    if (value < 1 || value > 8192) die("memory must be 1..8192 MiB");
    if (sizeof(void *) == 4 && value > 1024) die("memory above 1024 MiB requires a 64-bit build");
    return value;
}
#endif
