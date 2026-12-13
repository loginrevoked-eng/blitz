#ifndef PROTO_H
#define PROTO_H

#include "deser.h"

typedef enum {
    MSG_TASK,
    MSG_PLUG_POLL,
    MSG_PLUG_POLL_RESPONSE,
    MSG_PING,
    MSG_PONG,
    MSG_REGISTER,
    MSG_REGISTER_ACK,
    MSG_UNKNOWN,
} MessageType;

const char *message_type_to_str(MessageType type);
MessageType message_type_from_str(const char *s);

typedef struct {
    char plugin_name[128];
    char plugin_url[256];
    char plugin_entry[128];
    char *plugin_arguments[32];
    int plugin_arguments_count;
} PluggableTask;

typedef struct {
    char identity[128];
} PlugPoll;

typedef struct {
    int has_task;
    PluggableTask task;
    char message[128];
} PlugPollResponse;

typedef struct {
    char key[64];
    char value[64];
} StateEntry;

typedef struct {
    double instant;
    StateEntry state[32];
    int state_count;
} PingPong;

typedef struct {
    char name[64];
    char value[256];
} Paperwork;

typedef struct {
    char identity[128];
    Paperwork paperworks[32];
    int paperworks_count;
} RegisterRequest;

typedef struct {
    char pubkey[128];
    Paperwork paperworks[32];
    int paperworks_count;
} RegisterAcknowledge;

typedef enum {
    PROTO_OK = 0,
    PROTO_ERR_UNKNOWN_TYPE,
    PROTO_ERR_INVALID_BODY,
} ProtoStatus;

const char *proto_status_str(ProtoStatus status);

typedef struct {
    MessageType type;
    union {
        PluggableTask task;
        PlugPoll plug_poll;
        PlugPollResponse plug_poll_response;
        PingPong ping_pong;
        RegisterRequest register_request;
        RegisterAcknowledge register_ack;
    } body;
} ProtoMessage;

/* Parses a raw JSON line into a ProtoMessage. */
ProtoStatus proto_decode_line(const char *line, ProtoMessage *out);

/* Encodes a message into a newly allocated JSON string the caller must free(). */
char *proto_encode(MessageType type, const void *body);

#endif