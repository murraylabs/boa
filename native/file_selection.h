/* DOS-style file selection on a POSIX filesystem. Symlinks are never followed. */
#include <glob.h>

typedef enum { PATHS_NONE, PATHS_RECURSED, PATHS_SPECIFIED } PathMode;
typedef enum { COMMAND_ADD, COMMAND_EXTRACT, COMMAND_FLAT, COMMAND_LIST,
               COMMAND_DELETE, COMMAND_TEST } Command;
typedef struct {
    Command command;
    unsigned memory;
    bool memory_set, solid, recursive, include_hidden, force_compression;
    PathMode paths;
    const char *output;
    char **exclusions;
    size_t exclusion_count;
    char **files;
    size_t file_count;
    char *archive;
} Options;

typedef struct {
    char *disk_path;
    char *name;                 /* UTF-8, normalized relative archive pathname */
    char encoded_name[257];     /* Original format stores CP437 */
    unsigned attributes;
} InputFile;
typedef struct { InputFile *files; size_t count; } InputList;

static unsigned file_dos_attributes(const char *path, const struct stat *info)
{
    unsigned attributes = 0x20;
    char value[32];
    ssize_t length = getxattr(path, "user.DOSATTRIB", value, sizeof(value) - 1);
    if (length > 0) {
        value[length] = 0;
        attributes = strtoul(value, NULL, 0) & 0x27;
    }
    if (base_name(path)[0] == '.')
        attributes |= 2;
    if (!(info->st_mode & S_IWUSR))
        attributes |= 1;
    return attributes;
}

static void encode_filename(char encoded[257], const char *name)
{
    if (!*name || name[0] == '/' || strchr(name, ':') || strchr(name, '\\'))
        die("unsafe archive filename");
    char *copy = copy_string(name), *save;
    for (char *part = strtok_r(copy, "/", &save); part; part = strtok_r(NULL, "/", &save)) {
        if (!strcmp(part, ".") || !strcmp(part, ".."))
            die("stored paths must not contain . or .. components");
    }
    free(copy);
    iconv_t converter = iconv_open("CP437", "UTF-8");
    if (converter == (iconv_t)-1)
        die("CP437 conversion unavailable");
    char *input = (char *)name, *output = encoded;
    size_t input_left = strlen(name), output_left = 256;
    if (iconv(converter, &input, &input_left, &output, &output_left) == (size_t)-1)
        die("filename cannot be represented in BOA's 256-byte CP437 format");
    *output = 0;
    iconv_close(converter);
    for (unsigned char *p = (unsigned char *)encoded; *p; ++p)
        if (*p < 32 || strchr(":*?\"<>|", *p))
            die("filename contains DOS special characters");
}

static bool input_excluded(const Options *options, const char *path)
{
    while (!strncmp(path, "./", 2))
        path += 2;
    for (size_t i = 0; i < options->exclusion_count; ++i)
        if (dos_pattern(options->exclusions[i], path))
            return true;
    struct stat input_info, archive_info;
    return !stat(path, &input_info) && !stat(options->archive, &archive_info) &&
           input_info.st_dev == archive_info.st_dev && input_info.st_ino == archive_info.st_ino;
}

static void check_input_directory(const char *path)
{
    char checked[PATH_MAX];
    if (strlen(path) >= sizeof(checked))
        die("input directory path too long");
    strcpy(checked, *path ? path : ".");
    for (char *end = checked + 1;; ++end) {
        if (*end && *end != '/')
            continue;
        char saved = *end;
        *end = 0;
        struct stat info;
        if (lstat(checked, &info) || !S_ISDIR(info.st_mode))
            die("input directory is missing or contains a symlink");
        *end = saved;
        if (!saved)
            break;
    }
}

static void add_input(InputList *list, const Options *options,
                      const char *path, const char *relative)
{
    /* lstat protects only the final component; inspect explicit-file parents
     * too, not just the directories reached through recursive scanning. */
    char parent[PATH_MAX];
    if (strlen(path) >= sizeof(parent))
        die("input path too long");
    strcpy(parent, path);
    char *slash = strrchr(parent, '/');
    if (!slash)
        parent[0] = 0;
    else if (slash == parent)
        slash[1] = 0;
    else
        *slash = 0;
    check_input_directory(parent);
    struct stat info;
    if (lstat(path, &info) || !S_ISREG(info.st_mode))
        die("input must be a regular file (symlinks are not followed)");
    unsigned attributes = file_dos_attributes(path, &info);
    if ((!options->include_hidden && (attributes & 6)) || input_excluded(options, path))
        return;
    const char *name = options->paths == PATHS_NONE ? base_name(path) :
                       options->paths == PATHS_RECURSED ? relative : path;
    while (!strncmp(name, "./", 2))
        name += 2;
    char normalized[PATH_MAX];
    if (strlen(name) >= sizeof(normalized))
        die("archive pathname too long");
    strcpy(normalized, name);
    normalize_separators(normalized);
    name = normalized;
    InputFile entry = {.attributes = attributes};
    encode_filename(entry.encoded_name, name);
    for (size_t i = 0; i < list->count; ++i) {
        if (!strcasecmp(list->files[i].name, name)) {
            if (!strcmp(list->files[i].disk_path, path))
                return; /* overlapping user patterns */
            die("multiple input files map to the same archive pathname");
        }
    }
    entry.disk_path = copy_string(path);
    entry.name = copy_string(name);
    list->files = checked_realloc(list->files, (list->count + 1) * sizeof(entry));
    list->files[list->count++] = entry;
}

static void scan_directory(InputList *list, const Options *options,
                           const char *directory, const char *relative, const char *pattern)
{
    check_input_directory(directory);
    struct dirent **entries;
    int count = scandir(*directory ? directory : ".", &entries, NULL, alphasort);
    if (count < 0)
        die("cannot scan input directory");
    for (int i = 0; i < count; ++i) {
        const char *name = entries[i]->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..")) {
            free(entries[i]);
            continue;
        }
        char path[PATH_MAX], nested[PATH_MAX];
        join_path(path, sizeof(path), directory, name);
        join_path(nested, sizeof(nested), relative, name);
        struct stat info;
        if (lstat(path, &info))
            die("cannot inspect input file");
        bool visible = options->include_hidden || !(file_dos_attributes(path, &info) & 6);
        if (visible && !input_excluded(options, path)) {
            if (S_ISDIR(info.st_mode) && options->recursive)
                scan_directory(list, options, path, nested, pattern);
            else if (S_ISREG(info.st_mode) && dos_pattern(pattern, name))
                add_input(list, options, path, nested);
        }
        free(entries[i]);
    }
    free(entries);
}

static int compare_inputs(const void *left, const void *right)
{
    const InputFile *a = left, *b = right;
    return strcasecmp(a->name, b->name);
}

static InputList collect_inputs(const Options *options)
{
    InputList list = {0};
    for (size_t i = 0; i < options->file_count; ++i) {
        char specification[PATH_MAX];
        if (strlen(options->files[i]) >= sizeof(specification))
            die("input path too long");
        strcpy(specification, options->files[i]);
        normalize_separators(specification);
        struct stat info;
        if (!strpbrk(specification, "*?[") && !lstat(specification, &info)) {
            if (S_ISDIR(info.st_mode))
                scan_directory(&list, options, specification, "", "*");
            else if (options->recursive && S_ISREG(info.st_mode)) {
                char parent[PATH_MAX];
                strcpy(parent, specification);
                char *separator = strrchr(parent, '/');
                char pattern[PATH_MAX];
                strcpy(pattern, base_name(specification));
                if (!separator)
                    parent[0] = 0;
                else if (separator == parent)
                    separator[1] = 0;
                else
                    *separator = 0;
                scan_directory(&list, options, parent, "", pattern);
            } else
                add_input(&list, options, specification, base_name(specification));
            continue;
        }
        char *slash = strrchr(specification, '/');
        const char *pattern = slash ? slash + 1 : specification;
        char directory[PATH_MAX] = "";
        if (slash) {
            size_t length = slash - specification;
            memcpy(directory, specification, length);
            directory[length] = 0;
            if (!length)
                strcpy(directory, "/");
        }
        if (!strpbrk(directory, "*?[")) {
            scan_directory(&list, options, directory, "", pattern);
        } else {
            glob_t matches = {0};
            if (glob(directory, GLOB_ONLYDIR, NULL, &matches))
                die("input directory pattern did not match");
            for (size_t j = 0; j < matches.gl_pathc; ++j)
                scan_directory(&list, options, matches.gl_pathv[j], "", pattern);
            globfree(&matches);
        }
    }
    if (!list.count)
        die("no input files matched");
    qsort(list.files, list.count, sizeof(InputFile), compare_inputs);
    return list;
}

static void free_inputs(InputList *list)
{
    for (size_t i = 0; i < list->count; ++i) {
        free(list->files[i].disk_path);
        free(list->files[i].name);
    }
    free(list->files);
}
