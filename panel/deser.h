#ifndef DESER_H
#define DESER_H

#include <stddef.h>

#define JSMN_HEADER
#include "jsmn.h"

#define MAX_TOKENS 256

typedef struct {
    const char *json;      /* original text, not owned */
    jsmntok_t tokens[MAX_TOKENS];
    int token_count;
} Doc;

typedef enum {
    DESER_OK = 0,
    DESER_ERR_PARSE,
    DESER_ERR_NOT_FOUND,
    DESER_ERR_WRONG_TYPE,
    DESER_ERR_TOO_LONG,
} DeserStatus;

const char *deser_status_str(DeserStatus status);

DeserStatus doc_parse(Doc *doc, const char *text);

DeserStatus doc_get_str(const Doc *doc, int obj_tok, const char *key, char *out, size_t out_size);
DeserStatus doc_get_num(const Doc *doc, int obj_tok, const char *key, double *out);
DeserStatus doc_get_bool_is_null(const Doc *doc, int obj_tok, const char *key, int *out_is_null);

int doc_get_field_tok(const Doc *doc, int obj_tok, const char *key);

int doc_array_len(const Doc *doc, int arr_tok);
int doc_array_item_tok(const Doc *doc, int arr_tok, int index);

/* --- writer ----------------------------------------------------------------- */

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} Writer;

void writer_init(Writer *w);
void writer_free(Writer *w);
char *writer_take(Writer *w); /* caller owns, must free() */

void w_obj_begin(Writer *w);
void w_obj_end(Writer *w);
void w_arr_begin(Writer *w);
void w_arr_end(Writer *w);
void w_key(Writer *w, const char *key);
void w_str(Writer *w, const char *value);
void w_num(Writer *w, double value);
void w_null(Writer *w);

#endif