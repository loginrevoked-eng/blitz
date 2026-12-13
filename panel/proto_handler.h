#ifndef PROTO_HANDLER_H
#define PROTO_HANDLER_H

#include <pthread.h>
#include "db.h"
#include "proto.h"

#define MAX_PENDING_CLIENTS 64
#define MAX_QUEUE_LEN 32

typedef struct {
    char identity[128];
    PluggableTask queue[MAX_QUEUE_LEN];
    int queue_len;
} PendingTasks;

typedef struct {
    SqliteDB *db;
    pthread_mutex_t lock;
    PendingTasks pending[MAX_PENDING_CLIENTS];
    int pending_count;
} ProtoHandler;

void proto_handler_init(ProtoHandler *handler, SqliteDB *db);

RegisterAcknowledge ph_register_newbie(ProtoHandler *handler, const RegisterRequest *req);
PingPong ph_pong(const PingPong *req);
PlugPollResponse ph_plug_poll(ProtoHandler *handler, const PlugPoll *req);

/* Returns 0 if a reply should be sent (reply_type/out_body filled), -1 if no reply for this type. */
int proto_handler_dispatch(ProtoHandler *handler, const ProtoMessage *msg,
                            MessageType *reply_type, void *out_body);

#endif