/* BOA 0.58b encoder. New code is kept apart from the recovered model.
 * Each archive member starts a fresh model (method 1), with stored fallback.
 * The byte stream is unfiltered: BOA's optional multimedia transforms are not
 * needed for compatibility and can be added independently later.
 */
#include "codec_runtime.c"
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include <limits.h>
#include "range_encoder.h"
#include "model_state.h"
#include "encode_model.h"

static const char *unfinished_archive;

static void remove_unfinished_archive(void)
{
    if (unfinished_archive)
        unlink(unfinished_archive);
}

static void write_bytes(FILE *file, const void *bytes, size_t size)
{
    if (fwrite(bytes, 1, size, file) != size)
        die("cannot write archive");
}

static void write_u32(FILE *file, uint32_t value)
{
    uint8_t bytes[4] = {value, value >> 8, value >> 16, value >> 24};
    write_bytes(file, bytes, sizeof(bytes));
}

static const char *archive_basename(const char *path)
{
    const char *slash = strrchr(path, '/');
    const char *name = slash ? slash + 1 : path;
    if (!*name || strlen(name) > 256 || !strcmp(name, ".") || !strcmp(name, ".."))
        die("invalid input filename");
    /* ASCII is shared by UTF-8 and BOA's CP437. Reject unsupported conversion
     * rather than silently putting a different filename into the archive. */
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        if (*p < 32 || *p >= 127 || strchr("\\:*?\"<>|", *p))
            die("input filenames must be printable ASCII without DOS special characters");
    return name;
}

static void encode_member_named(FILE *archive, const char *path, const char *name,
                                bool force_compression, bool solid,
                                bool continuation, unsigned dos_attributes)
{
    FILE *source = fopen(path, "rb");
    if (!source)
        die("cannot open input file");
    struct stat metadata;
    if (fstat(fileno(source), &metadata) || !S_ISREG(metadata.st_mode) ||
        metadata.st_size < 0 || metadata.st_size > INT_MAX)
        die("input must be a regular file smaller than 2 GiB");
    unsigned size = (unsigned)metadata.st_size;
    const uint8_t *input = (const uint8_t *)"";
    if (size) {
        input = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fileno(source), 0);
        if (input == MAP_FAILED)
            die("cannot map input file");
    }
    FILE *compressed = tmpfile();
    if (!compressed)
        die("cannot create compressed temporary stream");
    encode_stream(compressed, input, size, continuation);
    long packed = ftell(compressed);
    if (packed < 0 || fflush(compressed))
        die("compressed stream exceeds supported size or write failed");
    bool stored = !solid && !force_compression && (unsigned long)packed >= size;
    uint32_t crc = boa_crc_finish(boa_crc_update(boa_crc_start(), (byte *)input, size));
    write_bytes(archive, name, strlen(name) + 1);
    write_u32(archive, metadata.st_mtime < 0 ? 0 : (uint32_t)metadata.st_mtime);
    uint8_t method = stored ? 0 : (continuation ? 2 : 1);
    write_bytes(archive, &method, 1);
    write_u32(archive, size);
    write_u32(archive, stored ? size : (unsigned)packed);
    write_u32(archive, crc);
    const uint8_t attributes[] = {3, 0, dos_attributes}; /* DOS archive attribute */
    write_bytes(archive, attributes, sizeof(attributes));
    if (stored) {
        write_bytes(archive, input, size);
    } else {
        rewind(compressed);
        uint8_t buffer[16384];
        size_t count;
        while ((count = fread(buffer, 1, sizeof(buffer), compressed)))
            write_bytes(archive, buffer, count);
        if (ferror(compressed))
            die("cannot read compressed temporary stream");
    }
    fprintf(stderr, "%s: %u -> %lu bytes (%s)\n", name, size,
            stored ? (unsigned long)size : (unsigned long)packed,
            stored ? "stored" : "compressed");
    fclose(compressed);
    if (size)
        munmap((void *)input, size);
    fclose(source);
}

int boa_encoder_main(int argc, char **argv)
{
    unsigned memory = 15;
    bool force_compression = false;
    int arg = 1;
    while (arg < argc && argv[arg][0] == '-') {
        if (!strcmp(argv[arg], "--force-compress")) {
            force_compression = true;
            ++arg;
        } else if (!strcmp(argv[arg], "-m") && arg + 1 < argc) {
            char *end;
            unsigned long value = strtoul(argv[arg + 1], &end, 10);
            if (!*argv[arg + 1] || *end || value < 1 || value > 15)
                die("memory must be 1..15 MiB");
            memory = value;
            arg += 2;
        } else {
            die("unknown encoder option");
        }
    }
    if (argc - arg < 2) {
        fprintf(stderr, "usage: boa-encoder [-m 1..15] [--force-compress] ARCHIVE FILE...\n");
        return 2;
    }
    const char *destination = argv[arg++];
    for (int i = arg; i < argc; ++i) {
        const char *name = archive_basename(argv[i]);
        for (int j = arg; j < i; ++j)
            if (!strcasecmp(name, archive_basename(argv[j])))
                die("duplicate archive basename");
    }
    FILE *archive = fopen(destination, "wbx");
    if (!archive)
        die("cannot create archive (destination must not exist)");
    unfinished_archive = destination;
    atexit(remove_unfinished_archive);
    initialize_model(memory);
    const uint8_t header[] = {'B', 'O', 'A', 0, 0x3a, 0, memory};
    write_bytes(archive, header, sizeof(header));
    for (; arg < argc; ++arg)
        encode_member_named(archive, argv[arg], archive_basename(argv[arg]),
                            force_compression, false, false, 0x20);
    const uint8_t terminator = 0;
    write_bytes(archive, &terminator, 1);
    if (fclose(archive))
        die("cannot finish archive");
    unfinished_archive = NULL;
    return 0;
}

#ifndef BOA_COMBINED
int main(int argc, char **argv)
{
    return boa_encoder_main(argc, argv);
}
#endif
