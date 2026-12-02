#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include "dyn_array.h"
#include "md4c-html.h"
#include "str.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#define STR(x) #x
#define MAX_NAME_LENGTH 512
#define HTML_SUFFIX ".html"

#define CHECK(f, reason)                                                                                               \
    do {                                                                                                               \
        if (f) {                                                                                                       \
            fprintf(stderr, reason);                                                                                   \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

#define PCHECK(f)                                                                                                      \
    do {                                                                                                               \
        if (f < 0) {                                                                                                   \
            perror(#f);                                                                                                \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

typedef struct Entity *EntityPtr;
typedef enum EntityType { DIRECTORY, PAGE } EntityType;

Array(EntityPtr);
Array(char);
Array(Span);

typedef struct PageMetadata {
    Array_Span lines;
    String *title;
    String *date;
    String *lang;
    size_t header_end_pos;
} PageMetadata;

typedef struct Entity {
    String *name;
    PageMetadata metadata;
    EntityType type;
    Array_EntityPtr children;
} Entity;

bool is_empty(const char *str) {
    if (*str == '\0') {
        return true;
    } else {
        return false;
    }
}

// awful
char *ltrim(char *str) {
    char *s = str;
    while (isspace(*s))
        s++;
    return s;
}

// awful pt2
char *rtrim(char *str) {
    size_t len = strlen(str);
    len--;
    while (len > 0) {
        if (isspace(str[len])) {
            str[len] = 0;
        } else {
            break;
        }
        len--;
    };
    return str;
}

// idc
char *trim(char *str) {
    char *s = ltrim(str);
    return rtrim(s);
}

Span char_array_get_lines(Span data, size_t *cursor) {
    if (*cursor > data.len) {
        return (Span){.len = 0, .data = NULL};
    }

    char *newline = memchr(&data.data[*cursor], '\n', data.len - *cursor);
    if (newline == NULL) {
        return (Span){.len = 0, .data = NULL};
    }
    ptrdiff_t diff = newline - (char *)&data.data[*cursor];

    *cursor += diff + 1;
    return (Span){.data = (uint8_t *)newline - diff, .len = diff};
}

void free_metadata(PageMetadata *metadata) {
    Span_array_free(&metadata->lines);
    string_free(metadata->title);
    string_free(metadata->date);
    string_free(metadata->lang);
}

PageMetadata extract_metadata(Span data) {
    PageMetadata metadata = {.lines = ArrayInitializer, .title = NULL, .date = NULL, .lang = NULL};
    const char *frontmatter_header = "---";
    bool first_header_found = false;

    size_t cursor = 0;
    Span line = {0};
    do {
        line = char_array_get_lines(data, &cursor);
        if (line.data == NULL) {
            break;
        }

        if (memcmp(line.data, frontmatter_header, strlen(frontmatter_header)) == 0) {
            // header found, is first or last?
            if (!first_header_found) {
                first_header_found = true;
                // skip collecting header line
                continue;
            } else {
                first_header_found = false;
            }
        }

        // first line is not frontmatter header, skip extraction
        if (!first_header_found) {
            metadata.header_end_pos = 0;
            break;
        }

        const char *value = memchr(line.data, ':', line.len);
        if (value != NULL && !is_empty(++value)) {
            char keybuf[MAX_NAME_LENGTH] = {0};
            char valuebuf[MAX_NAME_LENGTH] = {0};

            ptrdiff_t keylen = value - (char *)line.data - 1;
            size_t valuelen = line.len - keylen;

#define TITLE_KEY title
#define DATE_KEY date
#define LANG_KEY lang

#define KEY_MATCHES(key, line) keylen == sizeof(STR(key)) - 1 && memcmp(line.data, STR(key), keylen) == 0

            memset(keybuf, 0, MAX_NAME_LENGTH);
            memset(valuebuf, 0, MAX_NAME_LENGTH);

            memcpy(keybuf, line.data, keylen);
            memcpy(valuebuf, &line.data[keylen + 1], valuelen);

            char *key = trim(keybuf);
            char *value = trim(valuebuf);

            if (KEY_MATCHES(TITLE_KEY, line)) {
                metadata.title = string_from_cstr(value);
            } else if (KEY_MATCHES(DATE_KEY, line)) {
                metadata.date = string_from_cstr(value);
            } else if (KEY_MATCHES(LANG_KEY, line)) {
                metadata.lang = string_from_cstr(value);
            } else {
                Span_array_push(&metadata.lines, line);
            }

            printf("%s: %s\n", key, value);
        }

    } while (first_header_found);

    if (first_header_found) {
        fprintf(stderr, "unterminated frontmatter header\n");
        Span_array_free(&metadata.lines);
        metadata.header_end_pos = 0;
    }

    metadata.header_end_pos = cursor;
    ArrayForeach(node, metadata.lines) { printf("EXTRA METADATA: %.*s\n", (int)node.len, node.data); }

    return metadata;
}

const char *indent(int level) {
    const char *map[] = {"", "\t", "\t\t", "\t\t\t", "\t\t\t\t"};

    if (level < 0 || level > 4)
        return map[4];
    return map[level];
}

Entity *entity_new(EntityType type, const char *name) {
    Entity *entity = (Entity *)malloc(sizeof(Entity));
    entity->type = type;
    entity->name = string_from_cstr(name);
    entity->children = (Array_EntityPtr)ArrayInitializer;
    return entity;
}

void entity_push_child(Entity *parent, Entity *child) { EntityPtr_array_push(&parent->children, child); }

void entity_free(Entity *parent) {
    ArrayForeach(node, parent->children) { entity_free(node); }
    EntityPtr_array_free(&parent->children);
    string_free(parent->name);
    free(parent);
}

void entity_print(Entity *en, int level) {
    printf("%s%s:%.*s\n", indent(level), en->type == DIRECTORY ? "d" : "p", (int)en->name->len, en->name->data);
    ArrayForeach(node, en->children) { entity_print(node, level + 1); }
}

typedef struct GeneratorContext {
    Span top;
    Span bottom;
    Entity *tree;
} GeneratorContext;

int writeall(FILE *file, Span data) {
    size_t written = 0;
    do {
        written = fwrite(data.data, sizeof((*data.data)), data.len, file);
        if (written == 0) {
            perror("fwrite");
            return 1;
        }
    } while (data.len - written);

    return 0;
}

int fdwriteall(int fd, Span data) {
    size_t written = 0;
    do {
        written = write(fd, data.data, data.len);
        if (written < 0) {
            perror("write");
            return 1;
        }
    } while (data.len - written);

    return 0;
}

int fdcopyall(int in_fd, int out_fd, size_t size) {
    size_t written = 0;
    do {
        written = copy_file_range(in_fd, NULL, out_fd, NULL, size, 0);
        if (written <= 0) {
            perror("copy_file_range");
            return 1;
        }
    } while (size - written);

    return 0;
}

/**
 * Closes the fd after mmap of the file
 */
Span fdreadall(int fd, size_t size, int *err) {
    const uint8_t *file_data = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (file_data == MAP_FAILED) {
        perror("fdreadall: mmap");
        *err = errno;
        return (Span){.data = NULL, .len = 0};
    }

    if (close(fd)) {
        perror("fdreadall: close");
        *err = errno;
        return (Span){.data = NULL, .len = 0};
    }

    *err = 0;
    return (Span){.data = file_data, .len = size};
}

Span readall(const char *name, int *err) {
    int fd = open(name, O_RDONLY);
    if (fd == -1) {
        *err = errno;
        return (Span){.data = NULL, .len = 0};
    }

    struct stat s = {0};
    if (fstat(fd, &s)) {
        *err = errno;
        return (Span){.data = NULL, .len = 0};
    }

    *err = 0;
    return fdreadall(fd, s.st_size, err);
}

int closeall(Span *file_data) {
    if (munmap((void *)file_data->data, file_data->len)) {
        file_data->data = NULL;
        file_data->len = 0;
        return 1;
    }

    file_data->data = NULL;
    file_data->len = 0;

    return 0;
}

void process(const MD_CHAR *data, MD_SIZE size, void *userdata) {
    Array_char *out = userdata;
    // fprintf(stdout, "L: %.*s\n", size, data);
    char_array_push_multiple(out, (char *)data, size);
}

int read_and_parse(int fd, size_t file_size, Array_char *out, PageMetadata *metadata) {
    int err = 0;
    Span file_data = fdreadall(fd, file_size, &err);
    if (err) {
        perror("read_and_parse");
        return 1;
    }

    *metadata = extract_metadata(file_data);
    printf("frontmatter header ends at %lu\n", metadata->header_end_pos);

    if (md_html((const char *)file_data.data+metadata->header_end_pos, file_data.len-metadata->header_end_pos, process, out, 0, 0)) {
        fprintf(stderr, "md_html failed\n");
        return 1;
    }

    if (closeall(&file_data)) {
        perror("fdcloseall");
        return 1;
    }

    return 0;
}

const char *extname(const char *filename) {
    const char *ext = strrchr(filename, '.');
    if (ext == NULL)
        return "";
    return ext + 1;
}

int walk(GeneratorContext *context, EntityPtr parent, DIR *input, DIR *output) {
    Array_char out = ArrayInitializer;
    int output_dir_fd = dirfd(output);
    if (!output_dir_fd) {
        perror("dirfd");
        return 1;
    }

    int input_dir_fd = dirfd(input);
    if (!input_dir_fd) {
        perror("dirfd");
        return 1;
    }

    struct dirent *ent = NULL;
    while ((ent = readdir(input), ent)) {
        if (ent->d_name[0] == '.') {
            continue;
        }

        struct stat f = {0};
        if (fstatat(input_dir_fd, ent->d_name, &f, 0)) {
            perror("fstat");
            return 1;
        }

        if (S_ISLNK(f.st_mode)) {
            continue;
        }

        bool is_dir = S_ISDIR(f.st_mode);

        printf("dirent: %s, is_dir: %d\n", ent->d_name, is_dir);

        size_t filename_len = strlen(ent->d_name);

        if (is_dir) {
            int in_dir_fd = openat(input_dir_fd, ent->d_name, O_RDONLY | O_DIRECTORY);
            if (in_dir_fd == -1) {
                perror("openat dir_fd");
                return 1;
            }
            DIR *in_dir = fdopendir(in_dir_fd);
            if (in_dir == NULL) {
                perror("fdopendir dir_fd");
                return 1;
            }

            if (mkdirat(output_dir_fd, ent->d_name, 0770) && errno != EEXIST) {
                perror("mkdirat");
                return 1;
            }
            int out_dir_fd = openat(output_dir_fd, ent->d_name, O_RDONLY | O_DIRECTORY);
            if (out_dir_fd == -1) {
                perror("openat dir_fd");
                return 1;
            }

            DIR *out_dir = fdopendir(out_dir_fd);
            if (out_dir == NULL) {
                perror("fdopendir dir_fd");
                return 1;
            }

            Entity *entity = entity_new(DIRECTORY, ent->d_name);
            entity_push_child(parent, entity);

            int res = walk(context, entity, in_dir, out_dir);
            if (res) {
                return res;
            }

            PCHECK(closedir(in_dir));
            PCHECK(closedir(out_dir));

            continue;
        }

        char name[MAX_NAME_LENGTH];
        memset(name, 0, MAX_NAME_LENGTH);
        if (filename_len + sizeof(HTML_SUFFIX) > MAX_NAME_LENGTH) {
            fprintf(stderr, "filename (%s) is longer than " STR(MAX_NAME_LENGTH) " chars", ent->d_name);
            return 1;
        }
        memcpy(name, ent->d_name, filename_len);

        const char *ext = extname(ent->d_name);
        ptrdiff_t name_len = filename_len;
        if (ext && ext[0] != '\0') {
            name_len = ext - ent->d_name - 1;
        }
        memcpy(&name[name_len], HTML_SUFFIX, sizeof(HTML_SUFFIX));
        // name[name_len] = '\0';

        printf("ext: %s - name: %s - diff: %lu\n", ext, name, name_len);

        int fd = openat(input_dir_fd, ent->d_name, O_RDONLY);
        if (fd == -1) {
            perror("openat");
            return 1;
        }

        if (f.st_size == 0) {
            continue;
        }

        if (strcmp(ext, "md") != 0) {

            int out_fd = openat(output_dir_fd, ent->d_name, O_CREAT | O_WRONLY | O_TRUNC, 0770);
            if (out_fd == -1) {
                perror("openat");
                return 1;
            }

            CHECK(fdcopyall(fd, out_fd, f.st_size), "copying file failed");

            PCHECK(close(fd));
            PCHECK(close(out_fd));

            continue;
        }

        if (parent == context->tree && strcmp(ent->d_name, "index.md") == 0) {
            // skip processing index, we need all posts first
            // TODO: make this generic for every folder, not just for the root
            printf("skipping root index.md\n");
            continue;
        }

        PageMetadata metadata;
        if (read_and_parse(fd, f.st_size, &out, &metadata)) {
            fprintf(stderr, "read_and_parse failed!\n");
            return 1;
        }

        // fprintf(stdout, "size: %lu\n%.*s", out.count, (int)out.count, out.data);
        int html_file_fd = openat(output_dir_fd, name, O_CREAT | O_WRONLY | O_TRUNC, 0770);
        if (html_file_fd == -1) {
            perror("openat");
            return 1;
        }

        printf("[walk] writing %s\n", name);
        CHECK(fdwriteall(html_file_fd, context->top), "fdwriteall");
        CHECK(fdwriteall(html_file_fd, ArrayToSpan(out)), "fdwriteall");
        CHECK(fdwriteall(html_file_fd, context->bottom), "fdwriteall");

        if (close(html_file_fd)) {
            perror("close");
            return 1;
        }

        Entity *entity = entity_new(PAGE, name);
        entity->metadata = metadata;
        entity_push_child(parent, entity);
    }

    char_array_free(&out);

    return 0;
}

int main(int argc, char **argv) {
    const char *content_dir_path = "./test/";
    const char *out_dir_path = "./out/";

    if (mkdir(out_dir_path, 0770) && errno != EEXIST) {
        perror("mkdir");
        return 1;
    }

    DIR *out_dir = opendir(out_dir_path);
    if (out_dir == NULL) {
        perror("fdopendir");
        return 1;
    }

    DIR *content_dir = opendir(content_dir_path);
    if (!content_dir) {
        perror("opendir");
        return 1;
    }

    int err = 0;
    Span top = readall("top.html", &err);
    if (err) {
        perror("readall");
        return 1;
    }

    Span bottom = readall("bottom.html", &err);
    if (err) {
        perror("readall");
        return 1;
    }

    GeneratorContext context = (GeneratorContext){.top = top, .bottom = bottom};
    Entity *root = entity_new(DIRECTORY, "root");
    context.tree = root;

    walk(&context, context.tree, content_dir, out_dir);

    entity_print(root, 0);

    Array_char index_out = ArrayInitializer;
    // TEMPORARY HACK
    {
        Span index = readall("./blog/index.md", &err);
        if (err) {
            perror("readall");
            return 1;
        }

        if (md_html((const char *)index.data, index.len, process, &index_out, 0, 0)) {
            fprintf(stderr, "md_html failed\n");
            return 1;
        }

        if (closeall(&index)) {
            perror("fdcloseall");
            return 1;
        }

        // TODO: huge hack, generate links for toplevel dirs (and pages contained within dirs)
        ArrayForeach(toplevel_node, context.tree->children) {
            if (toplevel_node->type != DIRECTORY) {
                continue;
            }

            ArrayForeach(node, toplevel_node->children) {
                if (node->type != PAGE) {
                    continue;
                }

#define MAX_TEMP_BUF 1024
                char buf[MAX_TEMP_BUF] = {0};
                int len =
                    snprintf(buf, MAX_TEMP_BUF, "<a href=\"%s/%s\">%s</a>", toplevel_node->name->data, node->name->data,
                             node->metadata.title != NULL ? node->metadata.title->data : node->name->data);
                buf[MAX_TEMP_BUF - 1] = '\0';
                char_array_push_multiple(&index_out, buf, len);
            }
        }
    }

    int html_file_fd = openat(dirfd(out_dir), "index.html", O_CREAT | O_WRONLY | O_TRUNC, 0770);
    if (html_file_fd == -1) {
        perror("openat");
        return 1;
    }

    printf("[main] writing index.html\n");
    CHECK(fdwriteall(html_file_fd, context.top), "fdwriteall");
    CHECK(fdwriteall(html_file_fd, ArrayToSpan(index_out)), "fdwriteall");
    CHECK(fdwriteall(html_file_fd, context.bottom), "fdwriteall");

    PCHECK(close(html_file_fd));

    char_array_free(&index_out);

    CHECK(closeall(&top), "failed closing top.html");
    CHECK(closeall(&bottom), "failed closing bottom.html");

    if (closedir(content_dir)) {
        perror("closedir");
        return 1;
    }

    if (closedir(out_dir)) {
        perror("closedir");
        return 1;
    }

    entity_free(context.tree);

    context.tree = NULL;
}
