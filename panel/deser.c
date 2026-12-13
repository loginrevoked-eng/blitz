#include "jsmn.h"
#include "deser.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

const char *deser_status_str(DeserStatus status) {
    switch (status) {
        case DESER_OK: return "ok";
        case DESER_ERR_PARSE: return "invalid JSON";
        case DESER_ERR_NOT_FOUND: return "field not found";
        case DESER_ERR_WRONG_TYPE: return "field had wrong type";
        case DESER_ERR_TOO_LONG: return "value too long for buffer";
        default: return "unknown error";
    }
}

DeserStatus doc_parse(Doc *doc, const char *text) {
    doc->json = text;

    jsmn_parser parser;
    jsmn_init(&parser);

    int count = jsmn_parse(&parser, text, strlen(text), doc->tokens, MAX_TOKENS);
    if (count < 1 || doc->tokens[0].type != JSMN_OBJECT) {
        return DESER_ERR_PARSE;
    }

    doc->token_count = count;
    return DESER_OK;
}

static int tok_eq(const Doc *doc, const jsmntok_t *tok, const char *s) {
    size_t len = (size_t)(tok->end - tok->start);
    return tok->type == JSMN_STRING &&
           strlen(s) == len &&
           strncmp(doc->json + tok->start, s, len) == 0;
}

static int skip(const Doc *doc, int i) {
    if (i >= doc->token_count) return i;

    const jsmntok_t *t = &doc->tokens[i];
    int children = (t->type == JSMN_OBJECT) ? t->size * 2
                 : (t->type == JSMN_ARRAY)  ? t->size
                 : 0;

    i++;
    for (int c = 0; c < children; c++) {
        i = skip(doc, i);
    }
    return i;
}

int doc_get_field_tok(const Doc *doc, int obj_tok, const char *key) {
    if (obj_tok < 0 || obj_tok >= doc->token_count) return -1;
    const jsmntok_t *obj = &doc->tokens[obj_tok];
    if (obj->type != JSMN_OBJECT) return -1;

    int i = obj_tok + 1;
    for (int n = 0; n < obj->size; n++) {
        const jsmntok_t *key_tok = &doc->tokens[i];
        int value_tok = i + 1;

        if (tok_eq(doc, key_tok, key)) {
            return value_tok;
        }
        i = skip(doc, value_tok);
    }
    return -1;
}

DeserStatus doc_get_str(const Doc *doc, int obj_tok, const char *key, char *out, size_t out_size) {
    int v = doc_get_field_tok(doc, obj_tok, key);
    if (v < 0) return DESER_ERR_NOT_FOUND;

    const jsmntok_t *t = &doc->tokens[v];
    if (t->type != JSMN_STRING) return DESER_ERR_WRONG_TYPE;

    size_t len = (size_t)(t->end - t->start);
    if (len + 1 > out_size) return DESER_ERR_TOO_LONG;

    memcpy(out, doc->json + t->start, len);
    out[len] = '\0';
    return DESER_OK;
}

DeserStatus doc_get_num(const Doc *doc, int obj_tok, const char *key, double *out) {
    int v = doc_get_field_tok(doc, obj_tok, key);
    if (v < 0) return DESER_ERR_NOT_FOUND;

    const jsmntok_t *t = &doc->tokens[v];
    if (t->type != JSMN_PRIMITIVE) return DESER_ERR_WRONG_TYPE;

    char buf[64];
    size_t len = (size_t)(t->end - t->start);
    if (len + 1 > sizeof(buf)) return DESER_ERR_TOO_LONG;

    memcpy(buf, doc->json + t->start, len);
    buf[len] = '\0';

    if (buf[0] == 't' || buf[0] == 'f' || buf[0] == 'n') return DESER_ERR_WRONG_TYPE;

    *out = atof(buf);
    return DESER_OK;
}

DeserStatus doc_get_bool_is_null(const Doc *doc, int obj_tok, const char *key, int *out_is_null) {
    int v = doc_get_field_tok(doc, obj_tok, key);
    if (v < 0) return DESER_ERR_NOT_FOUND;

    const jsmntok_t *t = &doc->tokens[v];
    *out_is_null = (t->type == JSMN_PRIMITIVE && t->end - t->start == 4 &&
                    strncmp(doc->json + t->start, "null", 4) == 0);
    return DESER_OK;
}

int doc_array_len(const Doc *doc, int arr_tok) {
    if (arr_tok < 0 || arr_tok >= doc->token_count) return -1;
    const jsmntok_t *t = &doc->tokens[arr_tok];
    if (t->type != JSMN_ARRAY) return -1;
    return t->size;
}

int doc_array_item_tok(const Doc *doc, int arr_tok, int index) {
    if (arr_tok < 0 || arr_tok >= doc->token_count) return -1;
    const jsmntok_t *arr = &doc->tokens[arr_tok];
    if (arr->type != JSMN_ARRAY || index < 0 || index >= arr->size) return -1;

    int i = arr_tok + 1;
    for (int n = 0; n < index; n++) {
        i = skip(doc, i);
    }
    return i;
}

/* --- writer ------------------------------------------------------------- */

void writer_init(Writer *w) {
    w->cap = 256;
    w->data = malloc(w->cap);
    w->data[0] = '\0';
    w->len = 0;
}

void writer_free(Writer *w) {
    free(w->data);
    w->data = NULL;
    w->len = 0;
    w->cap = 0;
}

char *writer_take(Writer *w) {
    char *out = w->data;
    w->data = NULL;
    w->len = 0;
    w->cap = 0;
    return out;
}

static void ensure(Writer *w, size_t extra) {
    if (w->len + extra + 1 > w->cap) {
        while (w->len + extra + 1 > w->cap) w->cap *= 2;
        w->data = realloc(w->data, w->cap);
    }
}

static void raw(Writer *w, const char *s) {
    size_t n = strlen(s);
    ensure(w, n);
    memcpy(w->data + w->len, s, n);
    w->len += n;
    w->data[w->len] = '\0';
}

static void raw_char(Writer *w, char c) {
    ensure(w, 1);
    w->data[w->len++] = c;
    w->data[w->len] = '\0';
}

static int needs_comma(Writer *w) {
    if (w->len == 0) return 0;
    char last = w->data[w->len - 1];
    return last != '{' && last != '[' && last != ':';
}

static void w_comma_if_needed(Writer *w) {
    if (needs_comma(w)) raw_char(w, ',');
}

void w_obj_begin(Writer *w) { w_comma_if_needed(w); raw_char(w, '{'); }
void w_obj_end(Writer *w)   { raw_char(w, '}'); }
void w_arr_begin(Writer *w) { w_comma_if_needed(w); raw_char(w, '['); }
void w_arr_end(Writer *w)   { raw_char(w, ']'); }

void w_key(Writer *w, const char *key) {
    w_comma_if_needed(w);
    raw_char(w, '"');
    raw(w, key);
    raw(w, "\":");
}

static void write_escaped_string(Writer *w, const char *s) {
    raw_char(w, '"');
    for (const char *p = s; *p; p++) {
        switch (*p) {
            case '"':  raw(w, "\\\""); break;
            case '\\': raw(w, "\\\\"); break;
            case '\n': raw(w, "\\n"); break;
            case '\t': raw(w, "\\t"); break;
            case '\r': raw(w, "\\r"); break;
            default:
                if ((unsigned char)*p < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", *p);
                    raw(w, buf);
                } else {
                    raw_char(w, *p);
                }
        }
    }
    raw_char(w, '"');
}

void w_str(Writer *w, const char *value) {
    w_comma_if_needed(w);
    write_escaped_string(w, value);
}

void w_num(Writer *w, double value) {
    w_comma_if_needed(w);
    char buf[64];
    if (value == (long long)value) {
        snprintf(buf, sizeof(buf), "%lld", (long long)value);
    } else {
        snprintf(buf, sizeof(buf), "%g", value);
    }
    raw(w, buf);
}

void w_null(Writer *w) {
    w_comma_if_needed(w);
    raw(w, "null");
}