#include "../../posix_sync.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "picker_internal.h"
#include "../addr/exclusion.h"
#include "../crypto/feistel.h"
#include "../crypto/random.h"
#include "time.h"

static uint64_t picker_bucket_total_items(const picker_t *picker, const bucket_t *bucket)
{
    uint64_t total = bucket->width;
    if (picker->ports.len != 0)
        total *= picker->ports.len;
    return total;
}

static void bucket_list_remove_swap(bucket_list_t *list, size_t index)
{
    if (list == NULL || index >= list->len)
        return;
    list->buckets[index] = list->buckets[list->len - 1];
    --list->len;
}

static DWORD WINAPI picker_cooldown_worker(LPVOID picker_void)
{
    picker_t *picker = picker_void;
    picker_state_t *state = picker_state(picker);
    AcquireSRWLockExclusive(&state->lock);
    while (!state->stop) {
        if (bucket_list_is_empty(state->cooldown)) {
            SleepConditionVariableSRW(&state->cooldown_nonempty, &state->lock, INFINITE, 0);
            continue;
        }
        uint64_t now = time_now_ns();
        size_t expired_count = 0;
        while (expired_count < state->cooldown->len) {
            bucket_t expired = state->cooldown->buckets[expired_count];
            if (expired.expires_at > now || !bucket_list_push(state->eligible, expired))
                break;
            ++expired_count;
        }
        if (expired_count != 0) {
            memmove(state->cooldown->buckets,
                state->cooldown->buckets + expired_count,
                (state->cooldown->len - expired_count) * sizeof(*state->cooldown->buckets));
            state->cooldown->len -= expired_count;
            WakeAllConditionVariable(&state->eligible_nonempty);
        }
        if (bucket_list_is_empty(state->cooldown))
            continue;
        DWORD wait_ms = time_remaining_ms(state->cooldown->buckets[0].expires_at, now);
        if (wait_ms == 0)
            wait_ms = 1;
        SleepConditionVariableSRW(&state->cooldown_nonempty, &state->lock, wait_ms, 0);
    }
    ReleaseSRWLockExclusive(&state->lock);
    return 0;
}

static int picker_append_buckets(bucket_list_t *eligible, uint64_t start,
    uint64_t end, uint32_t max_width)
{
    for (uint64_t offset = start; offset <= end;) {
        uint64_t width = end - offset + 1;
        if (width > max_width)
            width = max_width;
        bucket_t bucket = bucket_new(feistel_seed(), 0, (ipv4_t)offset, (uint32_t)width);
        if (!bucket_list_push(eligible, bucket))
            return 0;
        offset += width;
    }
    return 1;
}

typedef struct {
    bucket_list_t *eligible;
    uint32_t max_width;
    uint64_t total_ips;
} picker_eligible_context_t;

static int picker_append_eligible_range(uint64_t start, uint64_t end, void *context)
{
    picker_eligible_context_t *eligible = context;
    if (!picker_append_buckets(eligible->eligible, start, end, eligible->max_width))
        return 0;
    eligible->total_ips += end - start + 1;
    return 1;
}

static int init_eligible_list(picker_t *picker, picker_state_t *state)
{
    uint32_t max_width = picker->bucket_width;
    if (picker->ports.len != 0) {
        uint32_t width_limit = UINT32_MAX / picker->ports.len;
        if (width_limit == 0)
            width_limit = 1;
        if (max_width > width_limit)
            max_width = width_limit;
    }
    bucket_list_t *eligible_list = bucket_list_new();
    if (eligible_list == NULL)
        return 0;
    picker_eligible_context_t context = { eligible_list, max_width, 0 };
    if (!exclude_ranges(state->universe.start, state->universe.end,
            (picker->flags & PICKER_EXCLUDE_PRIVATE_RANGES) != 0,
            picker_append_eligible_range, &context)) {
        bucket_list_free(eligible_list);
        return 0;
    }
    bucket_list_free(state->eligible);
    state->eligible = eligible_list;
    state->total_ips = context.total_ips;
    return 1;
}

static void picker_auto_width(picker_t *picker, const cidr_range_t *range)
{
    if (!picker->bucket_width_set)
        picker->bucket_width = 1u << ((32u - range->prefix) / 2u);
}

static void picker_auto_cooldown(picker_t *picker)
{
    if (!picker->cooldown_set)
        picker->cooldown_ms = (uint32_t)(((uint64_t)picker->bucket_width * 5000u + 255u) / 256u);
}

picker_state_t *picker_state(picker_t *picker)
{
    return picker == NULL ? NULL : picker->state;
}

const picker_state_t *picker_const_state(const picker_t *picker)
{
    return picker == NULL ? NULL : picker->state;
}

picker_error_t picker_init(picker_t *picker)
{
    if (picker == NULL || picker->state != NULL || picker->cidr_text == NULL)
        return picker_set_error(picker, PICKER_ERROR_INVALID_ARGUMENT);
    cidr_range_t universe;
    if (!parse_cidr(&universe, picker->cidr_text))
        return picker_set_error(picker, PICKER_ERROR_INVALID_CIDR);
    picker_auto_width(picker, &universe);
    picker_auto_cooldown(picker);
    if (picker->bucket_width == 0) {
        return picker_set_error(picker, PICKER_ERROR_INVALID_ARGUMENT);
    }

    picker_state_t *state = calloc(1, sizeof *state);
    if (state == NULL) {
        return picker_set_error(picker, PICKER_ERROR_OUT_OF_MEMORY);
    }
    state->universe = universe;
    state->cooldown = bucket_list_new();
    if (state->cooldown == NULL) {
        bucket_list_free(state->eligible);
        bucket_list_free(state->cooldown);
        free(state);
        return picker_set_error(picker, PICKER_ERROR_OUT_OF_MEMORY);
    }
    InitializeSRWLock(&state->lock);
    InitializeConditionVariable(&state->eligible_nonempty);
    InitializeConditionVariable(&state->cooldown_nonempty);
    picker->state = state;

    if (!init_eligible_list(picker, state)) {
        picker->state = NULL;
        bucket_list_free(state->eligible);
        bucket_list_free(state->cooldown);
        free(state);
        return picker_set_error(picker, PICKER_ERROR_OUT_OF_MEMORY);
    }
    state->cooldown_worker = CreateThread(NULL, 0, picker_cooldown_worker, picker, 0, NULL);
    if (state->cooldown_worker == NULL) {
        picker->state = NULL;
        bucket_list_free(state->eligible);
        bucket_list_free(state->cooldown);
        free(state);
        return picker_set_error(picker, PICKER_ERROR_OUT_OF_MEMORY);
    }
    return picker_set_error(picker, PICKER_OK);
}

static int picker_put_cooldown(picker_t *picker, picker_state_t *state, size_t index,
    bucket_t *discarded, int *was_discarded)
{
    bucket_t bucket = state->eligible->buckets[index];
    bucket_list_remove_swap(state->eligible, index);
    if (bucket.permutation_current >= picker_bucket_total_items(picker, &bucket)) {
        if (discarded != NULL)
            *discarded = bucket;
        if (was_discarded != NULL)
            *was_discarded = 1;
        if (bucket_list_is_empty(state->eligible) && bucket_list_is_empty(state->cooldown))
            WakeAllConditionVariable(&state->eligible_nonempty);
        return 1;
    }
    bucket.expires_at = time_now_ns() + (uint64_t)picker->cooldown_ms * 1000000ULL;
    if (!bucket_list_push(state->cooldown, bucket)) {
        bucket.expires_at = 0;
        return bucket_list_push(state->eligible, bucket);
    }
    WakeConditionVariable(&state->cooldown_nonempty);
    return 1;
}

picker_error_t picker_pick(picker_t *picker, ipv4_t *out_ip, uint16_t *out_port)
{
    picker_state_t *state = picker_state(picker);
    if (state == NULL || out_ip == NULL || (picker->ports.len != 0 && out_port == NULL))
        return picker_set_error(picker, PICKER_ERROR_INVALID_ARGUMENT);
    AcquireSRWLockExclusive(&state->lock);
    while (bucket_list_is_empty(state->eligible) && !state->stop) {
        if (bucket_list_is_empty(state->cooldown))
            break;
        SleepConditionVariableSRW(&state->eligible_nonempty, &state->lock, INFINITE, 0);
    }
    if (state->stop) {
        ReleaseSRWLockExclusive(&state->lock);
        return picker_set_error(picker, PICKER_ERROR_STOPPED);
    }
    if (bucket_list_is_empty(state->eligible)) {
        ReleaseSRWLockExclusive(&state->lock);
        return picker_set_error(picker, PICKER_ERROR_EXHAUSTED);
    }

    size_t chosen = (size_t)random_u64(0, state->eligible->len - 1);
    bucket_t *bucket = bucket_list_at(state->eligible, chosen);
    uint64_t domain64 = (uint64_t)bucket->width * (picker->ports.len == 0 ? 1 : picker->ports.len);
    if (domain64 == 0 || domain64 > UINT32_MAX) {
        ReleaseSRWLockExclusive(&state->lock);
        return picker_set_error(picker, PICKER_ERROR_INVALID_RESUME_STATE);
    }
    uint32_t index;
    if (!feistel_permute(bucket->permutation_seed, bucket->permutation_current,
            (uint32_t)domain64, &index)) {
        ReleaseSRWLockExclusive(&state->lock);
        return picker_set_error(picker, PICKER_ERROR_INVALID_STATE);
    }
    ++bucket->permutation_current;
    *out_ip = bucket->start + (picker->ports.len == 0 ? index : index / picker->ports.len);
    if (out_port != NULL)
        *out_port = picker->ports.len == 0 ? 0 : picker->ports.items[index % picker->ports.len];
    bucket_t discarded;
    int was_discarded = 0;
    int moved = picker_put_cooldown(picker, state, chosen, &discarded, &was_discarded);
    ReleaseSRWLockExclusive(&state->lock);
    if (!moved)
        return picker_set_error(picker, PICKER_ERROR_OUT_OF_MEMORY);

    if (was_discarded && picker->beol_cb != NULL) {
        bucket_list_t completed = { &discarded, 1, 1 };
        if (picker->beol_cb(&completed, picker->beol_userdata) != 1)
            return picker_set_error(picker, PICKER_ERROR_BEOL_CALLBACK);
    }
    return picker_set_error(picker, PICKER_OK);
}

void picker_stop(picker_t *picker)
{
    picker_state_t *state = picker_state(picker);
    if (state == NULL)
        return;
    AcquireSRWLockExclusive(&state->lock);
    state->stop = 1;
    ReleaseSRWLockExclusive(&state->lock);
    WakeAllConditionVariable(&state->cooldown_nonempty);
    WakeAllConditionVariable(&state->eligible_nonempty);
    if (state->cooldown_worker != NULL) {
        WaitForSingleObject(state->cooldown_worker, INFINITE);
        CloseHandle(state->cooldown_worker);
        state->cooldown_worker = NULL;
    }
}

void picker_clear(picker_t *picker)
{
    if (picker == NULL)
        return;
    picker_state_t *state = picker_state(picker);
    if (state != NULL) {
        picker_stop(picker);
        bucket_list_free(state->eligible);
        bucket_list_free(state->cooldown);
        free(state);
    }
    free(picker->cidr_text);
    portlist_clear(&picker->ports);
    memset(picker, 0, sizeof *picker);
}

unsigned int picker_get_length(const picker_t *picker)
{
    const picker_state_t *state = picker_const_state(picker);
    if (state == NULL || state->total_ips > UINT_MAX)
        return state == NULL ? 0 : UINT_MAX;
    return (unsigned int)state->total_ips;
}
