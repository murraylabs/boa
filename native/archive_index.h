/* Bounded container indexing, shared by listing, selection and archive edits.
 * Record offsets allow untouched headers and payloads to be copied verbatim.
 */
#include <fnmatch.h>

typedef struct {
    char name[1025];
    uint32_t timestamp, original_size, packed_size, crc;
    unsigned method, attributes;
    int filter, stride;
    off_t start, payload, end;
} ArchiveMember;

typedef struct {
    FILE *file;
    unsigned memory;
    bool solid;
    ArchiveMember *members;
    size_t count;
    off_t trailing_bytes;
    struct stat identity;
} ArchiveIndex;

static void *checked_realloc(void *pointer, size_t size)
{
    void *result = realloc(pointer, size);
    if (!result)
        die("out of memory");
    return result;
}

static char *copy_string(const char *text)
{
    char *copy = strdup(text);
    if (!copy)
        die("out of memory");
    return copy;
}

static void join_path(char *result, size_t capacity, const char *left, const char *right)
{
    if (snprintf(result, capacity, "%s%s%s", left, *left && left[strlen(left) - 1] != '/' ? "/" : "", right) >= (int)capacity)
        die("path too long");
}

static const char *base_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static void normalize_separators(char *path)
{
    /* One spelling for selection, duplicate checks and stored filenames.
     * Preserve a root slash, but collapse repeated and trailing separators. */
    char *output = path;
    for (const char *input = path; *input; ++input) {
        char byte = *input == '\\' ? '/' : *input;
        if (byte == '/' && output > path && output[-1] == '/')
            continue;
        *output++ = byte;
    }
    if (output > path + 1 && output[-1] == '/')
        --output;
    *output = 0;
}

static bool dos_pattern(const char *pattern, const char *name)
{
    char normalized[PATH_MAX];
    if (strlen(pattern) >= sizeof(normalized))
        die("pattern too long");
    strcpy(normalized, pattern);
    normalize_separators(normalized);
    /* DOS treats *.* as all filenames, including names without an extension. */
    size_t length = strlen(normalized);
    if (length >= 3 && !strcmp(normalized + length - 3, "*.*"))
        normalized[length - 2] = 0;
    return fnmatch(normalized, name, FNM_CASEFOLD) == 0;
}

static bool selected_name(const char *name, char **patterns, size_t count)
{
    if (!count)
        return true;
    for (size_t i = 0; i < count; ++i)
        if (dos_pattern(patterns[i], name))
            return true;
    return false;
}

static ArchiveIndex index_archive(const char *path)
{
    ArchiveIndex index = {0};
    index.file = fopen(path, "rb");
    if (!index.file || fstat(fileno(index.file), &index.identity))
        die("cannot open archive");
    if (!S_ISREG(index.identity.st_mode) || index.identity.st_size < 8 ||
        index.identity.st_size > INT_MAX)
        die("archive must be a regular file smaller than 2 GiB");
    input_file = index.file;
    const unsigned char magic[] = {'B', 'O', 'A', 0, 0x3a};
    for (unsigned i = 0; i < sizeof(magic); ++i)
        if (read_byte() != magic[i])
            die("not a BOA 0.58b archive");
    index.solid = read_byte() != 0;
    index.memory = read_byte();
    if (index.memory < 1 || index.memory > 15)
        die("invalid archive memory setting");
    for (;;) {
        ArchiveMember member = {.filter = 0, .stride = 1};
        member.start = ftello(index.file);
        unsigned first = read_byte();
        if (!first)
            break;
        char raw[257];
        size_t length = 0;
        raw[length++] = first;
        for (;;) {
            unsigned byte = read_byte();
            if (!byte)
                break;
            if (length == 256)
                die("archive filename too long");
            raw[length++] = byte;
        }
        raw[length] = 0;
        member_name(member.name, sizeof(member.name), raw);
        member.timestamp = read_u32();
        unsigned flags = read_byte();
        member.method = flags & 63;
        if (flags & 128)
            member.filter = read_i16();
        if (flags & 64)
            member.stride = read_i16();
        member.original_size = read_u32();
        member.packed_size = read_u32();
        member.crc = read_u32();
        unsigned attributes = read_byte();
        if (attributes < 2)
            die("invalid attribute block");
        unsigned kind = read_byte();
        if (!kind && attributes < 3)
            die("truncated DOS attributes");
        for (unsigned i = 2; i < attributes; ++i) {
            unsigned byte = read_byte();
            if (i == 2 && !kind)
                member.attributes = byte;
        }
        member.payload = ftello(index.file);
        member.end = member.payload + member.packed_size;
        if (member.end > index.identity.st_size || member.method > 3 ||
            member.original_size > INT_MAX || member.filter < 0 || member.stride < 1)
            die("invalid or truncated archive member");
        if (member.method == 3 && (member.original_size || member.packed_size || member.crc))
            die("invalid directory member");
        for (size_t i = 0; i < index.count; ++i)
            if (!strcasecmp(index.members[i].name, member.name))
                die("duplicate archive member");
        index.members = checked_realloc(index.members, (index.count + 1) * sizeof(member));
        index.members[index.count++] = member;
        if (fseeko(index.file, member.end, SEEK_SET))
            die("cannot seek archive member");
    }
    index.trailing_bytes = index.identity.st_size - ftello(index.file);
    return index;
}

static void close_index(ArchiveIndex *index)
{
    if (index->file)
        fclose(index->file);
    free(index->members);
}

static void list_archive(ArchiveIndex *index, char **patterns, size_t pattern_count)
{
    printf("%s archive, %u MiB model\n", index->solid ? "SOLID" : "FLEXIBLE", index->memory);
    printf("     Size    Packed Method CRC32    Name\n");
    for (size_t i = 0; i < index->count; ++i) {
        ArchiveMember *member = &index->members[i];
        if (selected_name(member->name, patterns, pattern_count))
            printf("%9u %9u %6u %08x %s\n", member->original_size, member->packed_size,
                   member->method, member->crc, member->name);
    }
}
