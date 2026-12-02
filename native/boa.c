/* Unified C command line: BOA 0.58b commands plus readable subcommand aliases. */
#define BOA_COMBINED
#include "encoder.c"
#include "decoder.c"
#include "archive_index.h"
#include "archive_extract.h"
#include "file_selection.h"
#include "archive_edit.h"
#include "copy_mixer.h"

static int usage(FILE *stream, int status)
{
    fprintf(stream,
        "BOA reconstruction v2 (legacy and extended-memory formats)\n"
        "Usage: boa [command] [options] ARCHIVE [FILES/PATTERNS...]\n"
        "Commands: -a add/update (default), -x extract paths, -e extract flat,\n"
        "          -v list, -d delete, -t verify\n"
        "Aliases:  encode, decode, extract, list, delete, test\n"
        "Add options: -m1..8192 MiB (default 15), -s solid, -r recursive,\n"
        "             -p0 no paths, -pr recursed paths (default), -ps full paths,\n"
        "             -Xpattern exclude, -S include hidden/system\n"
        "Memory above 15 uses the extended format; i686 maximum is 1024 MiB.\n"
        "Experimental: --experimental-copy encode|decode MEMORY INPUT OUTPUT FEATURES\n"
        "Extensions: --output DIR (extract; default current directory),\n"
        "            --force-compress, -- ends options\n"
        "Missing archive extensions default to .b58. Existing extracted files\n"
        "are never overwritten. Solid archives cannot be edited.\n");
    return status;
}

static bool parse_command(const char *arg, Command *command)
{
    const char *names[][4] = {
        {"-a", "encode", "add", NULL}, {"-x", "decode", "extract", NULL},
        {"-e", "extract-flat", NULL, NULL}, {"-v", "list", NULL, NULL},
        {"-d", "delete", NULL, NULL}, {"-t", "test", NULL, NULL}
    };
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        for (unsigned j = 0; names[i][j]; ++j)
            if (!strcmp(arg, names[i][j])) {
                *command = (Command)i;
                return true;
            }
    return false;
}

static unsigned parse_memory(const char *text)
{
    return parse_model_memory(text);
}

static Options parse_options(int argc, char **argv)
{
    Options options = {.command = COMMAND_ADD, .memory = 15, .paths = PATHS_RECURSED};
    bool switches = true, command_seen = false, add_option = false;
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (switches && !strcmp(arg, "--")) {
            switches = false;
            continue;
        }
        Command command;
        if (switches && !options.archive && parse_command(arg, &command)) {
            if (command_seen)
                die("specify only one command");
            options.command = command;
            command_seen = true;
        } else if (switches && !strcmp(arg, "--output")) {
            if (++i == argc || !argv[i][0] || options.output)
                die("--output requires one directory");
            options.output = argv[i];
        } else if (switches && arg[0] == '-') {
            add_option = true;
            if (!strncmp(arg, "-m", 2)) {
                const char *number = arg + 2;
                if (!*number) {
                    if (++i == argc)
                        die("-m needs a memory size");
                    number = argv[i];
                }
                options.memory = parse_memory(number);
                options.memory_set = true;
            } else if (!strcmp(arg, "-s")) options.solid = true;
            else if (!strcmp(arg, "-r")) options.recursive = true;
            else if (!strcmp(arg, "-S")) options.include_hidden = true;
            else if (!strcmp(arg, "-p0")) options.paths = PATHS_NONE;
            else if (!strcmp(arg, "-pr")) options.paths = PATHS_RECURSED;
            else if (!strcmp(arg, "-ps")) options.paths = PATHS_SPECIFIED;
            else if (!strcmp(arg, "--force-compress")) options.force_compression = true;
            else if (!strncmp(arg, "-X", 2)) {
                const char *pattern = arg + 2;
                if (!*pattern) {
                    if (++i == argc)
                        die("-X requires a pattern");
                    pattern = argv[i];
                }
                options.exclusions = checked_realloc(options.exclusions,
                    (options.exclusion_count + 1) * sizeof(char *));
                options.exclusions[options.exclusion_count++] = (char *)pattern;
            } else die("unknown option (see boa --help)");
        } else if (!options.archive) {
            options.archive = copy_string(arg);
        } else {
            options.files = checked_realloc(options.files, (options.file_count + 1) * sizeof(char *));
            options.files[options.file_count++] = (char *)arg;
        }
    }
    if (!options.archive)
        die("archive name required (see boa --help)");
    if (add_option && options.command != COMMAND_ADD)
        die("compression and file-selection options apply only to -a");
    if (options.output && options.command != COMMAND_EXTRACT && options.command != COMMAND_FLAT)
        die("--output applies only to extraction");
    if ((options.command == COMMAND_ADD || options.command == COMMAND_DELETE) && !options.file_count)
        die("add/delete requires files or patterns");
    normalize_separators(options.archive);
    if (!strchr(base_name(options.archive), '.')) {
        size_t length = strlen(options.archive);
        options.archive = checked_realloc(options.archive, length + 5);
        memcpy(options.archive + length, ".b58", 5);
    }
    return options;
}

int main(int argc, char **argv)
{
    if (argc == 2 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h")))
        return usage(stdout, 0);
    if (argc < 2)
        return usage(stderr, 2);
    if (argc > 1 && !strcmp(argv[1], "--experimental-copy"))
        return copy_main(argc, argv);
    Options options = parse_options(argc, argv);
    if (options.command == COMMAND_ADD || options.command == COMMAND_DELETE) {
        write_or_edit_archive(&options);
    } else {
        ArchiveIndex index = index_archive(options.archive);
        if (options.command == COMMAND_LIST)
            list_archive(&index, options.files, options.file_count);
        else
            extract_index(&index, options.command == COMMAND_TEST ? NULL :
                          options.output ? options.output : ".",
                          options.command == COMMAND_FLAT, options.files, options.file_count);
        close_index(&index);
    }
    free(options.archive);
    free(options.files);
    free(options.exclusions);
    return 0;
}
