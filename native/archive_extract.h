/* Verify into a private staging tree before publishing any extracted files. */
#include <sys/xattr.h>

typedef struct {
    char **paths;
    size_t count;
} CreatedPaths;

static CreatedPaths published_paths;

static void rollback_published_paths(void)
{
    while (published_paths.count) {
        char *path = published_paths.paths[--published_paths.count];
        if (unlink(path))
            rmdir(path);
        free(path);
    }
    free(published_paths.paths);
    published_paths.paths = NULL;
}

static void remember_created_path(const char *path)
{
    published_paths.paths = checked_realloc(published_paths.paths,
        (published_paths.count + 1) * sizeof(char *));
    published_paths.paths[published_paths.count++] = copy_string(path);
}

static void make_output_directories(char *path, bool include_last)
{
    if (!*path)
        die("empty directory path");
    for (char *p = path + 1;; ++p) {
        if (*p && *p != '/')
            continue;
        char saved = *p;
        if (saved || include_last) {
            *p = 0;
            struct stat info;
            if (lstat(path, &info)) {
                if (errno != ENOENT || mkdir(path, 0700))
                    die("cannot create extraction directory");
                remember_created_path(path);
            } else if (!S_ISDIR(info.st_mode)) {
                die("extraction parent is not a directory (symlinks are not followed)");
            }
            *p = saved;
        }
        if (!saved)
            break;
    }
}

static void restore_file_metadata(const char *path, const ArchiveMember *member)
{
    struct timespec times[2] = {{(time_t)member->timestamp, 0}, {(time_t)member->timestamp, 0}};
    if (utimensat(AT_FDCWD, path, times, AT_SYMLINK_NOFOLLOW))
        die("cannot restore extracted timestamp");
    /* POSIX has no DOS hidden/system bits. Preserve them in the conventional
     * Samba user.DOSATTRIB xattr where supported, and map readonly to mode bits. */
    char value[16];
    int length = snprintf(value, sizeof(value), "0x%x", member->attributes);
    if (setxattr(path, "user.DOSATTRIB", value, length, 0) &&
        errno != ENOTSUP && errno != EOPNOTSUPP && errno != EPERM)
        die("cannot restore DOS attribute metadata");
    if (member->method != 3 && chmod(path, member->attributes & 1 ? 0400 : 0600))
        die("cannot restore readonly attribute");
}

static void extract_index(ArchiveIndex *index, const char *destination, bool flatten,
                          char **patterns, size_t pattern_count)
{
    char **names = calloc(index->count ? index->count : 1, sizeof(char *));
    if (!names)
        die("out of memory");
    size_t selected = 0;
    for (size_t i = 0; i < index->count; ++i) {
        ArchiveMember *member = &index->members[i];
        if (!selected_name(member->name, patterns, pattern_count))
            continue;
        if (flatten && member->method == 3)
            continue;
        names[i] = copy_string(flatten ? base_name(member->name) : member->name);
        for (size_t j = 0; j < i; ++j)
            if (names[j] && !strcasecmp(names[i], names[j]))
                die("extraction would create duplicate filenames");
        ++selected;
    }
    if (pattern_count && !selected)
        die("no archive members matched");

    if (destination) {
        /* Stage in the destination's filesystem; ordinary publication failures
         * roll back only files/directories created by this invocation. */
        atexit(rollback_published_paths);
        char root[PATH_MAX];
        if (strlen(destination) >= sizeof(root))
            die("output path too long");
        strcpy(root, destination);
        make_output_directories(root, true);
        for (size_t i = 0; i < index->count; ++i) {
            if (!names[i])
                continue;
            char target[PATH_MAX];
            join_path(target, sizeof(target), destination, names[i]);
            struct stat info;
            if (!lstat(target, &info)) {
                if (index->members[i].method != 3 || !S_ISDIR(info.st_mode))
                    die("extraction refuses to overwrite an existing path");
            } else if (errno != ENOENT) {
                die("cannot inspect extraction target");
            }
        }
        join_path(stage_path, sizeof(stage_path), destination, ".boa-stage-XXXXXX");
        if (!mkdtemp(stage_path)) {
            stage_path[0] = 0;
            die("cannot create extraction staging directory");
        }
        atexit(cleanup_stage);
    }

    initialize_model(index->memory);
    input_file = index->file;
    uint64_t bytes = 0;
    for (size_t i = 0; i < index->count; ++i) {
        ArchiveMember *member = &index->members[i];
        char target[PATH_MAX];
        bool writing = destination && names[i] && member->method != 3;
        if (writing) {
            join_path(target, sizeof(target), stage_path, names[i]);
            make_directories(target, false);
            output_file = fopen(target, "wbx");
        } else {
            output_file = fopen("/dev/null", "wb");
        }
        if (!output_file || fseeko(input_file, member->payload, SEEK_SET))
            die("cannot open member stream");
        /* Decode unselected members too: solid successors need their state. */
        decode_member(member->original_size, member->packed_size, member->method,
                      member->filter, member->stride, member->crc);
        if (fclose(output_file))
            die("cannot finish decoded member");
        output_file = NULL;
        if (names[i])
            bytes += member->original_size;
        if (writing)
            restore_file_metadata(target, member);
    }

    if (destination) {
        for (size_t i = 0; i < index->count; ++i) {
            if (!names[i])
                continue;
            char staged[PATH_MAX], target[PATH_MAX];
            join_path(target, sizeof(target), destination, names[i]);
            bool directory = index->members[i].method == 3;
            make_output_directories(target, directory);
            if (!directory) {
                join_path(staged, sizeof(staged), stage_path, names[i]);
                /* link is no-clobber even when the target appears after our
                 * preflight. It also works on filesystems without renameat2. */
                if (link(staged, target))
                    die("cannot publish extracted file (existing paths are never replaced)");
                remember_created_path(target);
            }
        }
        cleanup_stage();
        stage_path[0] = 0;
        while (published_paths.count)
            free(published_paths.paths[--published_paths.count]);
        free(published_paths.paths);
        published_paths.paths = NULL;
    }
    for (size_t i = 0; i < index->count; ++i)
        free(names[i]);
    free(names);
    printf("{\"members\":%zu,\"bytes\":%llu,\"crc_verified\":true,\"solid\":%s}\n",
           selected, (unsigned long long)bytes, index->solid ? "true" : "false");
}
