#include "proto.h"
#include <string.h>
#include <stdlib.h>

const char *message_type_to_str(MessageType type) {
    switch (type) {
        case MSG_TASK: return "task";
        case MSG_PLUG_POLL: return "plug_poll";
        case MSG_PLUG_POLL_RESPONSE: return "plug_poll_response";
        case MSG_PING: return "ping";
        case MSG_PONG: return "pong";
        case MSG_REGISTER: return "register";
        case MSG_REGISTER_ACK: return "register_ack";
        default: return "unknown";
    }
}

MessageType message_type_from_str(const char *s) {
    if (!s) return MSG_UNKNOWN;
    if (strcmp(s, "task") == 0) return MSG_TASK;
    if (strcmp(s, "plug_poll") == 0) return MSG_PLUG_POLL;
    if (strcmp(s, "plug_poll_response") == 0) return MSG_PLUG_POLL_RESPONSE;
    if (strcmp(s, "ping") == 0) return MSG_PING;
    if (strcmp(s, "pong") == 0) return MSG_PONG;
    if (strcmp(s, "register") == 0) return MSG_REGISTER;
    if (strcmp(s, "register_ack") == 0) return MSG_REGISTER_ACK;
    return MSG_UNKNOWN;
}

const char *proto_status_str(ProtoStatus status) {
    switch (status) {
        case PROTO_OK: return "ok";
        case PROTO_ERR_UNKNOWN_TYPE: return "unknown message type";
        case PROTO_ERR_INVALID_BODY: return "invalid message body";
        default: return "unknown error";
    }
}

/* --- decode helpers -------------------------------------------------------- */

static int decode_task(const Doc *doc, int obj_tok, PluggableTask *out) {
    memset(out, 0, sizeof(*out));

    if (doc_get_str(doc, obj_tok, "plugin_name", out->plugin_name, sizeof(out->plugin_name)) != DESER_OK) return -1;
    if (doc_get_str(doc, obj_tok, "plugin_url", out->plugin_url, sizeof(out->plugin_url)) != DESER_OK) return -1;
    if (doc_get_str(doc, obj_tok, "plugin_entry", out->plugin_entry, sizeof(out->plugin_entry)) != DESER_OK) return -1;

    int arr_tok = doc_get_field_tok(doc, obj_tok, "plugin_arguments");
    int n = doc_array_len(doc, arr_tok);
    if (n < 0) return -1;
    if (n > 32) n = 32;

    out->plugin_arguments_count = n;
    for (int i = 0; i < n; i++) {
        int item_tok = doc_array_item_tok(doc, arr_tok, i);
        char buf[256];
        if (doc_get_field_tok(doc, item_tok, "") == -1) { /* item is a plain string, not object */ }
        /* array items here are plain strings, read them directly via the token */
        const jsmntok_t *t = &doc->tokens[item_tok];
        size_t len = (size_t)(t->end - t->start);
        if (len >= sizeof(buf)) len = sizeof(buf) - 1;
        memcpy(buf, doc->json + t->start, len);
        buf[len] = '\0';
        out->plugin_arguments[i] = strdup(buf);
    }
    return 0;
}

static int decode_paperworks(const Doc *doc, int arr_tok, Paperwork *out, int *count) {
    int n = doc_array_len(doc, arr_tok);
    if (n < 0) return -1;
    if (n > 32) n = 32;
    *count = n;

    for (int i = 0; i < n; i++) {
        int item_tok = doc_array_item_tok(doc, arr_tok, i);
        if (doc_get_str(doc, item_tok, "name", out[i].name, sizeof(out[i].name)) != DESER_OK) return -1;
        if (doc_get_str(doc, item_tok, "value", out[i].value, sizeof(out[i].value)) != DESER_OK) return -1;
    }
    return 0;
}

static int decode_state(const Doc *doc, int arr_tok, StateEntry *out, int *count) {
    int n = doc_array_len(doc, arr_tok);
    if (n < 0) return -1;
    if (n > 32) n = 32;
    *count = n;

    for (int i = 0; i < n; i++) {
        int item_tok = doc_array_item_tok(doc, arr_tok, i);
        if (doc_get_str(doc, item_tok, "key", out[i].key, sizeof(out[i].key)) != DESER_OK) return -1;
        if (doc_get_str(doc, item_tok, "value", out[i].value, sizeof(out[i].value)) != DESER_OK) return -1;
    }
    return 0;
}

ProtoStatus proto_decode_line(const char *line, ProtoMessage *out) {
    Doc doc;
    if (doc_parse(&doc, line) != DESER_OK) return PROTO_ERR_INVALID_BODY;

    char type_buf[32];
    if (doc_get_str(&doc, 0, "type", type_buf, sizeof(type_buf)) != DESER_OK) return PROTO_ERR_INVALID_BODY;

    MessageType type = message_type_from_str(type_buf);
    if (type == MSG_UNKNOWN) return PROTO_ERR_UNKNOWN_TYPE;

    out->type = type;
    memset(&out->body, 0, sizeof(out->body));

    switch (type) {
        case MSG_TASK:
            if (decode_task(&doc, 0, &out->body.task) < 0) return PROTO_ERR_INVALID_BODY;
            break;

        case MSG_PLUG_POLL:
            if (doc_get_str(&doc, 0, "identity", out->body.plug_poll.identity,
                             sizeof(out->body.plug_poll.identity)) != DESER_OK)
                return PROTO_ERR_INVALID_BODY;
            break;

        case MSG_PLUG_POLL_RESPONSE: {
            if (doc_get_str(&doc, 0, "message", out->body.plug_poll_response.message,
                             sizeof(out->body.plug_poll_response.message)) != DESER_OK)
                return PROTO_ERR_INVALID_BODY;

            int is_null = 1;
            doc_get_bool_is_null(&doc, 0, "task", &is_null);

            if (!is_null) {
                int task_tok = doc_get_field_tok(&doc, 0, "task");
                if (decode_task(&doc, task_tok, &out->body.plug_poll_response.task) < 0)
                    return PROTO_ERR_INVALID_BODY;
                out->body.plug_poll_response.has_task = 1;
            }
            break;
        }

        case MSG_PING:
        case MSG_PONG: {
            double instant;
            if (doc_get_num(&doc, 0, "instant", &instant) != DESER_OK) return PROTO_ERR_INVALID_BODY;
            out->body.ping_pong.instant = instant;

            int arr_tok = doc_get_field_tok(&doc, 0, "state");
            if (decode_state(&doc, arr_tok, out->body.ping_pong.state, &out->body.ping_pong.state_count) < 0)
                return PROTO_ERR_INVALID_BODY;
            break;
        }

        case MSG_REGISTER: {
            if (doc_get_str(&doc, 0, "identity", out->body.register_request.identity,
                             sizeof(out->body.register_request.identity)) != DESER_OK)
                return PROTO_ERR_INVALID_BODY;

            int arr_tok = doc_get_field_tok(&doc, 0, "paperworks");
            if (decode_paperworks(&doc, arr_tok, out->body.register_request.paperworks,
                                   &out->body.register_request.paperworks_count) < 0)
                return PROTO_ERR_INVALID_BODY;
            break;
        }

        case MSG_REGISTER_ACK: {
            if (doc_get_str(&doc, 0, "pubkey", out->body.register_ack.pubkey,
                             sizeof(out->body.register_ack.pubkey)) != DESER_OK)
                return PROTO_ERR_INVALID_BODY;

            int arr_tok = doc_get_field_tok(&doc, 0, "paperworks");
            if (decode_paperworks(&doc, arr_tok, out->body.register_ack.paperworks,
                                   &out->body.register_ack.paperworks_count) < 0)
                return PROTO_ERR_INVALID_BODY;
            break;
        }

        default:
            return PROTO_ERR_UNKNOWN_TYPE;
    }

    return PROTO_OK;
}

/* --- encode ------------------------------------------------------------- */

static void encode_task(Writer *w, const PluggableTask *t) {
    w_obj_begin(w);
    w_key(w, "plugin_name"); w_str(w, t->plugin_name);
    w_key(w, "plugin_url"); w_str(w, t->plugin_url);
    w_key(w, "plugin_entry"); w_str(w, t->plugin_entry);
    w_key(w, "plugin_arguments");
    w_arr_begin(w);
    for (int i = 0; i < t->plugin_arguments_count; i++) w_str(w, t->plugin_arguments[i]);
    w_arr_end(w);
    w_obj_end(w);
}

static void encode_paperworks(Writer *w, const Paperwork *list, int count) {
    w_arr_begin(w);
    for (int i = 0; i < count; i++) {
        w_obj_begin(w);
        w_key(w, "name"); w_str(w, list[i].name);
        w_key(w, "value"); w_str(w, list[i].value);
        w_obj_end(w);
    }
    w_arr_end(w);
}

static void encode_state(Writer *w, const StateEntry *list, int count) {
    w_arr_begin(w);
    for (int i = 0; i < count; i++) {
        w_obj_begin(w);
        w_key(w, "key"); w_str(w, list[i].key);
        w_key(w, "value"); w_str(w, list[i].value);
        w_obj_end(w);
    }
    w_arr_end(w);
}

char *proto_encode(MessageType type, const void *body) {
    Writer w;
    writer_init(&w);

    w_obj_begin(&w);
    w_key(&w, "type"); w_str(&w, message_type_to_str(type));

    switch (type) {
        case MSG_TASK: {
            const PluggableTask *t = body;
            w_key(&w, "plugin_name"); w_str(&w, t->plugin_name);
            w_key(&w, "plugin_url"); w_str(&w, t->plugin_url);
            w_key(&w, "plugin_entry"); w_str(&w, t->plugin_entry);
            w_key(&w, "plugin_arguments");
            w_arr_begin(&w);
            for (int i = 0; i < t->plugin_arguments_count; i++) w_str(&w, t->plugin_arguments[i]);
            w_arr_end(&w);
            break;
        }

        case MSG_PLUG_POLL: {
            const PlugPoll *p = body;
            w_key(&w, "identity"); w_str(&w, p->identity);
            break;
        }

        case MSG_PLUG_POLL_RESPONSE: {
            const PlugPollResponse *r = body;
            w_key(&w, "task");
            if (r->has_task) {
                encode_task(&w, &r->task);
            } else {
                w_null(&w);
            }
            w_key(&w, "message"); w_str(&w, r->message);
            break;
        }

        case MSG_PING:
        case MSG_PONG: {
            const PingPong *p = body;
            w_key(&w, "instant"); w_num(&w, p->instant);
            w_key(&w, "state"); encode_state(&w, p->state, p->state_count);
            break;
        }

        case MSG_REGISTER: {
            const RegisterRequest *r = body;
            w_key(&w, "identity"); w_str(&w, r->identity);
            w_key(&w, "paperworks"); encode_paperworks(&w, r->paperworks, r->paperworks_count);
            break;
        }

        case MSG_REGISTER_ACK: {
            const RegisterAcknowledge *r = body;
            w_key(&w, "pubkey"); w_str(&w, r->pubkey);
            w_key(&w, "paperworks"); encode_paperworks(&w, r->paperworks, r->paperworks_count);
            break;
        }

        default:
            break;
    }

    w_obj_end(&w);
    return writer_take(&w);
}