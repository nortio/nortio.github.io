#ifndef __DBUS_STR_H_
#define __DBUS_STR_H_
#include <stdlib.h>
#include <string.h>
#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
typedef struct {
    size_t len;
    char data[];
} String;

static inline void replace_cstr(char *src, size_t len, char f, char r) {
    for (size_t i = 0; i < len; i++) {
        if (src[i] == f) {
            src[i] = r;
        }
    }
}

static inline String *string_from_str(const char *str, size_t len) {
    String *newstr = (String*)malloc(sizeof(*newstr) + sizeof(char) * (len + 1));
    newstr->len = len;
    memcpy(newstr->data, str, len * sizeof(char));
    newstr->data[len] = '\0';
    return newstr;
}

static inline String *string_from_cstr(const char *str) {
    size_t literal_len = strlen(str);
    return string_from_str(str, literal_len);
}

static inline String *string_new() {
    String *newstr = (String*)malloc(sizeof(String) + sizeof(char));
    newstr->len = 0;
    newstr->data[0] = '\0';
    return newstr;
}

static inline void string_free(String *str) { if(str != NULL) free(str); }

static inline void string_replace(String *src, char f, char r) { replace_cstr(src->data, src->len, f, r); }

/**
 * Returns new string, does not mutate original
 */
static inline String *string_cat_new(String *a, String *b) {
    size_t newstr_len = a->len + b->len;
    String *newstr = (String*)malloc(sizeof(*newstr) + sizeof(char) * (newstr_len + 1));
    newstr->len = newstr_len;
    newstr->data[newstr_len] = '\0';
    memcpy(newstr->data, a->data, a->len * sizeof(char));
    memcpy(&newstr->data[a->len], b->data, b->len * sizeof(char));
    return newstr;
}

static inline String *string_cat_cstr_new(String *dst, char *src) {
    String *b = string_from_cstr(src);
    String *res = string_cat_new(dst, b);
    string_free(b);
    return res;
}


#define MIN(a, b) ((a) < (b) ? (a) : (b))

static inline int string_cmp_str(String *a, const char *str, size_t b_len) {
    if (a->len > b_len) {
        return a->data[b_len] - '\0';
    } else if (b_len > a->len) {
        return '\0' - str[a->len];
    } else {
        // a.len == b_len
        return memcmp(a->data, str, a->len);
    }
}

static inline int string_cmp(String *a, String *b) { return string_cmp_str(a, b->data, b->len); }

static inline int string_cmp_cstr(String *a, const char *str) {
    size_t len = strlen(str);
    return string_cmp_str(a, str, len);
}

#define string_cat(a, b)                                                                                               \
    do {                                                                                                               \
        String *res;                                                                                                   \
        res = string_cat_new(a, b);                                                                                    \
        string_free(a);                                                                                                \
        a = res;                                                                                                       \
    } while (0)

#define string_cat_cstr(a, b)                                                                                          \
    do {                                                                                                               \
        String *res;                                                                                                   \
        res = string_cat_cstr_new(a, b);                                                                               \
        string_free(a);                                                                                                \
        a = res;                                                                                                       \
    } while (0)

#ifdef __cplusplus
}
#endif
#endif // __DBUS_STR_H_
