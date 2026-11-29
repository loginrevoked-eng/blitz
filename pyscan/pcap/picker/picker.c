#include <windows.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "cidr.h"
#include "feistel.h"
#include "logging.h"
#include "picker.h"
#include "exclusion.h"
#include "random.h"
#include "resume.h"
#include "time.h"

static atomic_uint cached_total_ips = 0;

static uint64_t BucketTotalItems(const IpPicker *picker, const Bucket *bucket)
{
    uint64_t width = (uint64_t)(bucket->end - bucket->start + 1);
    if (picker->ports != NULL && picker->ports_len > 0)
        return width * (uint64_t)picker->ports_len;
    return width;
}

static Bucket BucketForRange(uint64_t start, uint64_t end, uint32_t bucket_width, uint64_t *actual_width)
{
    *actual_width = end - start + 1;
    if (*actual_width > bucket_width)
        *actual_width = bucket_width;
    uint32_t seed = FeistelSeed();
    return BucketNew(seed, 0, (Ipv4)start, (Ipv4)(start + *actual_width - 1));
}

static int AppendBuckets(BucketList *eligible, uint64_t start, uint64_t end, uint32_t bucket_width)
{
    for (uint64_t offset = start; offset <= end;) {
        uint64_t actual_width;
        Bucket bucket = BucketForRange(offset, end, bucket_width, &actual_width);
        if (!BucketListPush(eligible, bucket))
            return 0;
        offset += actual_width;
    }
    return 1;
}

typedef struct {
    BucketList *eligible;
    uint32_t bucket_width;
    uint64_t total_ips;
} EligibleRangeContext;

static int AppendEligibleRange(uint64_t start, uint64_t end, void *context)
{
    EligibleRangeContext *rc = (EligibleRangeContext *)context;
    if (!AppendBuckets(rc->eligible, start, end, rc->bucket_width))
        return 0;
    rc->total_ips += (end - start + 1);
    return 1;
}

static void IpPicker_SetEligible(IpPicker *picker, Bucket bucket)
{
    bucket.expires_at = 0;
    BucketListPush(picker->eligible, bucket);
}

static void BucketListRemoveSwap(BucketList *list, size_t index)
{
    if (list == NULL || index >= list->len)
        return;
    list->buckets[index] = list->buckets[list->len - 1];
    --list->len;
}

void IpPicker_SetPorts(IpPicker *picker, const uint16_t *ports, uint32_t ports_len)
{
    if (picker == NULL)
        return;
    picker->ports = ports;
    picker->ports_len = ports_len;
}

DWORD WINAPI IpPicker_CooldownWorker(LPVOID picker_void)
{
    IpPicker *picker = (IpPicker *)picker_void;
    BucketList *cooldown = picker->cooldown;

    AcquireSRWLockExclusive(&picker->threading.lock);
    while (!picker->threading.stop) {
        if (BucketListIsEmpty(cooldown)) {
            SleepConditionVariableSRW(&picker->threading.cooldown_nonempty, &picker->threading.lock, INFINITE, 0);
            continue;
        }

        uint64_t now = TimeNowNs();
        int moved = 0;
        size_t expired_count = 0;
        while (expired_count < cooldown->len) {
            Bucket *expired = &cooldown->buckets[expired_count];
            if (expired->expires_at > now)
                break;
            IpPicker_SetEligible(picker, *expired);
            ++expired_count;
            moved = 1;
        }
        if (expired_count != 0) {
            memmove(cooldown->buckets, cooldown->buckets + expired_count,
                (cooldown->len - expired_count) * sizeof(*cooldown->buckets));
            cooldown->len -= expired_count;
        }

        if (moved)
            WakeAllConditionVariable(&picker->threading.eligible_nonempty);
        if (BucketListIsEmpty(cooldown))
            continue;

        DWORD wait_ms = TimeRemainingMs(BucketListAt(cooldown, 0)->expires_at, now);
        SleepConditionVariableSRW(&picker->threading.cooldown_nonempty, &picker->threading.lock, wait_ms, 0);
    }

    ReleaseSRWLockExclusive(&picker->threading.lock);
    return 0;
}

static void IpPicker_PutCooldown(IpPicker *picker, size_t bucket_index)
{
    Bucket clone = *BucketListAt(picker->eligible, bucket_index);
    BucketListRemoveSwap(picker->eligible, bucket_index);

    if (clone.permutation_current >= BucketTotalItems(picker, &clone)) {
        Debug("bucket dropped, all of its targets have been picked\n");
        if (BucketListIsEmpty(picker->eligible) && BucketListIsEmpty(picker->cooldown))
            WakeAllConditionVariable(&picker->threading.eligible_nonempty);
        return;
    }

    clone.expires_at = TimeNowNs() + (uint64_t)picker->config.cooldown_period * 1000000ULL;
    BucketListPush(picker->cooldown, clone);
    WakeConditionVariable(&picker->threading.cooldown_nonempty);
}

static int IpPicker_PickInternal(IpPicker *picker, int use_ports, Ipv4 *out_ip, uint16_t *out_port, uint64_t *picked_index)
{
    AcquireSRWLockExclusive(&picker->threading.lock);

    if (BucketListIsEmpty(picker->eligible) && !picker->threading.stop)
        Warn("Pool Exhausted! waiting for a bucket to come off cooldown...\n");

    while (BucketListIsEmpty(picker->eligible) && !picker->threading.stop) {
        if (BucketListIsEmpty(picker->cooldown))
            break;
        SleepConditionVariableSRW(&picker->threading.eligible_nonempty, &picker->threading.lock, INFINITE, 0);
    }

    if (picker->threading.stop || BucketListIsEmpty(picker->eligible)) {
        ReleaseSRWLockExclusive(&picker->threading.lock);
        return 0;
    }

    size_t draw = (size_t)RandomU64(0, picker->eligible->len - 1);
    Bucket *bucket = BucketListAt(picker->eligible, draw);

    uint32_t bucket_width = bucket->end - bucket->start + 1;
    uint32_t domain = use_ports ? (bucket_width * picker->ports_len) : bucket_width;

    uint32_t index;
    FeistelPermute(bucket->permutation_seed, (uint32_t)bucket->permutation_current, domain, &index);
    bucket->permutation_current++;

    Ipv4 pick_ip = use_ports ? (bucket->start + (index / picker->ports_len)) : (bucket->start + index);
    uint16_t pick_port = use_ports ? picker->ports[index % picker->ports_len] : 0;

    uint64_t index_at_pick = bucket->permutation_current - 1;
    IpPicker_PutCooldown(picker, draw);

    ReleaseSRWLockExclusive(&picker->threading.lock);
    *out_ip = pick_ip;
    if (out_port != NULL)
        *out_port = pick_port;
    if (picked_index != NULL)
        *picked_index = index_at_pick;
    return 1;
}

int IpPicker_Pick(IpPicker *picker, Ipv4 *out, uint64_t *picked_index)
{
    if (picker == NULL || out == NULL)
        return 0;
    return IpPicker_PickInternal(picker, 0, out, NULL, picked_index);
}

int IpPicker_PickPair(IpPicker *picker, Ipv4 *out_ip, uint16_t *out_port, uint64_t *picked_index)
{
    if (picker == NULL || out_ip == NULL || out_port == NULL ||
        picker->ports == NULL || picker->ports_len == 0)
        return 0;
    return IpPicker_PickInternal(picker, 1, out_ip, out_port, picked_index);
}

uint64_t IpPicker_InitialExhaustionCount(const IpPicker *picker)
{
    return picker == NULL || picker->eligible == NULL ? 0 : (uint64_t)picker->eligible->len;
}

unsigned int IpPicker_GetLength(void)
{
    return atomic_load_explicit(&cached_total_ips, memory_order_relaxed);
}

void IpPicker_Stop(IpPicker *picker)
{
    if (picker == NULL)
        return;
    IpPicker_RequestStop(picker);
    if (picker->coowldown_worker == NULL)
        return;
    WaitForSingleObject(picker->coowldown_worker, INFINITE);
    CloseHandle(picker->coowldown_worker);
    picker->coowldown_worker = NULL;
}

void IpPicker_RequestStop(IpPicker *picker)
{
    if (picker == NULL)
        return;
    AcquireSRWLockExclusive(&picker->threading.lock);
    picker->threading.stop = 1;
    ReleaseSRWLockExclusive(&picker->threading.lock);
    WakeAllConditionVariable(&picker->threading.cooldown_nonempty);
    WakeAllConditionVariable(&picker->threading.eligible_nonempty);
}

int InitEligibleList(IpPicker *picker)
{
    if (picker == NULL || picker->universe == NULL || picker->config.bucket_width == 0 ||
        picker->universe->start > picker->universe->end)
        return 0;

    if (CidrRangeLen(picker->universe) == 0)
        return 0;

    BucketList *eligible = BucketListNew();
    if (eligible == NULL)
        return 0;

    uint32_t safe_width = picker->config.bucket_width;
    if (picker->ports != NULL && picker->ports_len > 0) {
        uint32_t max_width = UINT32_MAX / picker->ports_len;
        if (max_width == 0)
            max_width = 1;
        if (safe_width > max_width)
            safe_width = max_width;
    }

    EligibleRangeContext rc = {
        .eligible = eligible,
        .bucket_width = safe_width,
        .total_ips = 0
    };
    if (!ExcludeRanges(picker->universe->start, picker->universe->end,
            picker->config.exclude_private_ranges, AppendEligibleRange, &rc)) {
        BucketListFree(eligible);
        return 0;
    }

    BucketListFree(picker->eligible);
    picker->eligible = eligible;
    atomic_store_explicit(&cached_total_ips, (unsigned int)rc.total_ips, memory_order_relaxed);
    return 1;
}

void IpPicker_Finalize(IpPicker *picker)
{
    if (!picker)
        return;
    if (picker->coowldown_worker)
        IpPicker_Stop(picker);
    BucketListFree(picker->cooldown);
    BucketListFree(picker->eligible);
    free(picker->universe);
    free(picker);
}
