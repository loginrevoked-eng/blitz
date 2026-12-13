#include "proto_handler.h"
#include <string.h>
#include <time.h>
#include <stdio.h>

void proto_handler_init(ProtoHandler *handler, SqliteDB *db) {
    handler->db = db;
    handler->pending_count = 0;
    memset(handler->pending, 0, sizeof(handler->pending));
    pthread_mutex_init(&handler->lock, NULL);

    DbField columns[] = {
        {"identity", "TEXT"},
        {"pubkey", "TEXT NOT NULL"},
        {"registered_at", "REAL NOT NULL"},
    };
    db_create_table(db, "newbies", columns, 3, "identity");
}
RegisterAcknowledge ph_register_newbie(ProtoHandler *handler, const RegisterRequest *req) {
    RegisterAcknowledge ack;
    memset(&ack, 0, sizeof(ack));

    snprintf(ack.pubkey, sizeof(ack.pubkey), "pk-%s-%ld", req->identity, (long)time(NULL));

    /* Only identity/pubkey/registered_at are real columns on "newbies".
     * paperworks is NOT written to the row anymore -- it's still echoed
     * back in the ack below, it just doesn't go in the DB. */
    DbField row[3];
    int n = 0;
    snprintf(row[n].name, sizeof(row[n].name), "identity");
    snprintf(row[n].value, sizeof(row[n].value), "%s", req->identity);
    n++;
    snprintf(row[n].name, sizeof(row[n].name), "pubkey");
    snprintf(row[n].value, sizeof(row[n].value), "%s", ack.pubkey);
    n++;
    snprintf(row[n].name, sizeof(row[n].name), "registered_at");
    snprintf(row[n].value, sizeof(row[n].value), "%ld", (long)time(NULL));
    n++;

    pthread_mutex_lock(&handler->lock);
    int rc = db_upsert_row(handler->db, "newbies", row, n, "identity");
    pthread_mutex_unlock(&handler->lock);

    if (rc != 0) {
        fprintf(stderr, "register: db_upsert_row failed for identity=%s (rc=%d)\n",
                req->identity, rc);
        /* Demo-level handling: ack still goes out with the pubkey we
         * generated, since RegisterAcknowledge has no error field. Fine
         * for a demo; add a success flag if you need the agent to know. */
    }

    ack.paperworks_count = req->paperworks_count;
    memcpy(ack.paperworks, req->paperworks, sizeof(Paperwork) * (size_t)req->paperworks_count);
    return ack;
}

PingPong ph_pong(const PingPong *req) {
    PingPong reply;
    reply.instant = (double)time(NULL);
    reply.state_count = req->state_count;
    memcpy(reply.state, req->state, sizeof(StateEntry) * (size_t)req->state_count);
    return reply;
}

static PendingTasks *find_pending_locked(ProtoHandler *handler, const char *identity) {
    for (int i = 0; i < handler->pending_count; i++) {
        if (strcmp(handler->pending[i].identity, identity) == 0) return &handler->pending[i];
    }
    return NULL;
}

PlugPollResponse ph_plug_poll(ProtoHandler *handler, const PlugPoll *req) {
    PlugPollResponse resp;
    memset(&resp, 0, sizeof(resp));

    pthread_mutex_lock(&handler->lock);

    PendingTasks *pt = find_pending_locked(handler, req->identity);
    if (!pt || pt->queue_len == 0) {
        resp.has_task = 0;
        snprintf(resp.message, sizeof(resp.message), "%s",
                 pt ? "no plugin pending" : "no plugin assigned");
        pthread_mutex_unlock(&handler->lock);
        return resp;
    }

    resp.has_task = 1;
    resp.task = pt->queue[0];
    memmove(pt->queue, pt->queue + 1, (size_t)(pt->queue_len - 1) * sizeof(PluggableTask));
    pt->queue_len--;
    resp.message[0] = '\0';

    pthread_mutex_unlock(&handler->lock);
    return resp;
}

int proto_handler_dispatch(ProtoHandler *handler, const ProtoMessage *msg,
                            MessageType *reply_type, void *out_body) {
    switch (msg->type) {
        case MSG_PING:
            *reply_type = MSG_PONG;
            *(PingPong *)out_body = ph_pong(&msg->body.ping_pong);
            return 0;

        case MSG_REGISTER:
            *reply_type = MSG_REGISTER_ACK;
            *(RegisterAcknowledge *)out_body = ph_register_newbie(handler, &msg->body.register_request);
            return 0;

        case MSG_PLUG_POLL:
            *reply_type = MSG_PLUG_POLL_RESPONSE;
            *(PlugPollResponse *)out_body = ph_plug_poll(handler, &msg->body.plug_poll);
            return 0;

        default:
            return -1;
    }
}