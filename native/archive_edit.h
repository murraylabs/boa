/* Copy-on-write archive updates. The original is replaced only after the new
 * file is complete, flushed, and the original's identity is checked again. */
#include <sys/file.h>

static void verify_index_payloads(ArchiveIndex *index)
{
    input_file = index->file;
    output_file = fopen("/dev/null", "wb");
    if (!output_file)
        die("cannot open verification sink");
    for (size_t i = 0; i < index->count; ++i) {
        ArchiveMember *member = &index->members[i];
        if (fseeko(input_file, member->payload, SEEK_SET))
            die("cannot seek original archive");
        decode_member(member->original_size, member->packed_size, member->method,
                      member->filter, member->stride, member->crc);
    }
    fclose(output_file);
    output_file = NULL;
}

static bool replaced_member(const ArchiveMember *member, const InputList *inputs)
{
    for (size_t i = 0; i < inputs->count; ++i)
        if (!strcasecmp(member->name, inputs->files[i].name))
            return true;
    return false;
}

static void copy_record(FILE *output, ArchiveIndex *index, const ArchiveMember *member)
{
    if (fseeko(index->file, member->start, SEEK_SET))
        die("cannot seek preserved archive member");
    off_t remaining = member->end - member->start;
    uint8_t buffer[32768];
    while (remaining) {
        size_t count = remaining > sizeof(buffer) ? sizeof(buffer) : (size_t)remaining;
        if (fread(buffer, 1, count, index->file) != count)
            die("cannot read preserved archive member");
        write_bytes(output, buffer, count);
        remaining -= count;
    }
}

static bool same_archive_identity(const struct stat *left, const struct stat *right)
{
    return left->st_dev == right->st_dev && left->st_ino == right->st_ino &&
           left->st_size == right->st_size &&
           left->st_mtim.tv_sec == right->st_mtim.tv_sec &&
           left->st_mtim.tv_nsec == right->st_mtim.tv_nsec;
}

static bool path_is_parent(const char *parent, const char *child)
{
    size_t length = strlen(parent);
    return !strncasecmp(parent, child, length) && child[length] == '/';
}

static void check_edit_paths(const ArchiveIndex *old, const InputList *inputs)
{
    for (size_t i = 0; i < inputs->count; ++i) {
        const char *name = inputs->files[i].name;
        for (size_t j = 0; j < i; ++j) {
            const char *other = inputs->files[j].name;
            if (path_is_parent(name, other) || path_is_parent(other, name))
                die("input files would create a file/directory path conflict");
        }
        for (size_t j = 0; j < old->count; ++j) {
            const ArchiveMember *member = &old->members[j];
            if (replaced_member(member, inputs))
                continue;
            if (path_is_parent(name, member->name) ||
                (member->method != 3 && path_is_parent(member->name, name)))
                die("archive edit would create a file/directory path conflict");
        }
    }
}

static void write_or_edit_archive(const Options *options)
{
    struct stat existing;
    bool exists = !lstat(options->archive, &existing);
    if (!exists && errno != ENOENT)
        die("cannot inspect destination archive");
    if (exists && !S_ISREG(existing.st_mode))
        die("destination archive must be a regular file, not a symlink");
    if (!exists && options->command == COMMAND_DELETE)
        die("cannot delete from a missing archive");

    ArchiveIndex old = {0};
    unsigned memory = options->memory;
    if (exists) {
        old = index_archive(options->archive);
        if (old.solid || options->solid)
            die("solid archives cannot be updated or deleted from (as in BOA 0.58b)");
        for (size_t i = 0; i < old.count; ++i)
            if (old.members[i].method == 2)
                die("cannot edit an archive containing solid continuation members");
        if (options->memory_set && options->memory != old.memory)
            die("archive edits must retain the original memory setting");
        memory = old.memory;
        if (flock(fileno(old.file), LOCK_EX | LOCK_NB))
            die("archive is locked by another editor");
    }

    InputList inputs = {0};
    if (options->command == COMMAND_ADD)
        inputs = collect_inputs(options);
    check_edit_paths(&old, &inputs);
    size_t removed = 0;
    if (options->command == COMMAND_DELETE) {
        for (size_t i = 0; i < old.count; ++i)
            removed += selected_name(old.members[i].name, options->files, options->file_count);
        if (!removed)
            die("no archive members matched deletion patterns");
    }
    initialize_model(memory);
    if (exists)
        verify_index_payloads(&old);

    char temporary[PATH_MAX], parent[PATH_MAX];
    if (strlen(options->archive) >= sizeof(parent))
        die("archive path too long");
    strcpy(parent, options->archive);
    char *slash = strrchr(parent, '/');
    if (!slash)
        strcpy(parent, ".");
    else if (slash == parent)
        slash[1] = 0;
    else
        *slash = 0;
    join_path(temporary, sizeof(temporary), parent, ".boa-write-XXXXXX");
    int descriptor = mkstemp(temporary);
    if (descriptor < 0)
        die("cannot create temporary archive beside destination");
    /* The callback must outlive this stack frame even on normal completion. */
    unfinished_archive = copy_string(temporary);
    atexit(remove_unfinished_archive);
    FILE *output = fdopen(descriptor, "wb");
    if (!output)
        die("cannot open temporary archive stream");
    const uint8_t header[] = {'B', 'O', 'A', 0, 0x3a, options->solid, memory};
    write_bytes(output, header, sizeof(header));
    for (size_t i = 0; i < inputs.count; ++i) {
        InputFile *entry = &inputs.files[i];
        encode_member_named(output, entry->disk_path, entry->encoded_name,
                            options->force_compression, options->solid,
                            options->solid && i > 0, entry->attributes);
    }
    size_t preserved = 0;
    for (size_t i = 0; i < old.count; ++i) {
        bool omit = options->command == COMMAND_DELETE ?
            selected_name(old.members[i].name, options->files, options->file_count) :
            replaced_member(&old.members[i], &inputs);
        if (!omit) {
            copy_record(output, &old, &old.members[i]);
            ++preserved;
        }
    }
    const uint8_t terminator = 0;
    write_bytes(output, &terminator, 1);
    if (ftello(output) > INT_MAX)
        die("completed archive exceeds the supported 2 GiB size");
    if (fflush(output) || (exists && fchmod(descriptor, existing.st_mode & 0777)) || fsync(descriptor))
        die("cannot flush completed archive");
    if (fclose(output))
        die("cannot finish completed archive");
    if (exists) {
        struct stat now;
        if (lstat(options->archive, &now) || !same_archive_identity(&old.identity, &now))
            die("original archive changed during editing; original left untouched");
        if (rename(temporary, options->archive))
            die("cannot atomically replace original archive");
    } else {
        if (link(temporary, options->archive))
            die("cannot publish archive (destination must not already exist)");
        if (unlink(temporary))
            die("cannot remove temporary archive link");
    }
    free((void *)unfinished_archive);
    unfinished_archive = NULL;
    if (exists)
        close_index(&old);
    free_inputs(&inputs);
    printf("%zu new/replaced, %zu preserved, %zu deleted members\n", inputs.count, preserved, removed);
}
