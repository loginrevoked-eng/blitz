#define PY_SSIZE_T_CLEAN
#include <Python.h>
#include <structmember.h>

#define log synblast_log
#include "synblast/pump/ctx.h"
#undef log
#include "synblast/packet/config.h"
#include "synblast/picker/addr/cidr.h"
#include "synblast/pump/stats.h"
#include "synblast/route/route.h"
#include "synblast/picker/bucket/deser.h"
#include "synblast/picker/json/json.h"
#include "synblast/picker/json/value.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    PyObject_HEAD
    PyObject *cidr;
    PyObject *ports;
    PyObject *key;
    uint32_t source_port;
    uint32_t pps;
    uint32_t tick_ms;
    uint32_t bucket_width;
    uint32_t cooldown_ms;
    syn_scan_ctx_t *ctx;
    int stopped;
    char callback_error[512];
} PySynScanCtx;

typedef struct {
    PyObject_HEAD
    unsigned long long started;
    unsigned long long pkts;
    unsigned long long open;
    unsigned long long closed;
    unsigned long long alive;
    unsigned long long tx;
    unsigned long long rx;
    unsigned long long space;
    unsigned long long covered;
} PySynBlastStats;

static PyTypeObject SynScanCtxType;
static PyTypeObject SynBlastStatsType;
static PyObject *PySynScanCtx_beol_cb(PySynScanCtx *self, PyObject *buckets);

static PyObject *PySynBlastStats_summary(PySynBlastStats *self,
                                         PyObject *Py_UNUSED(ignored))
{
    time_t now = time(NULL);
    unsigned long long elapsed = self->started != 0 && now != (time_t)-1 &&
        (unsigned long long)now >= self->started
        ? (unsigned long long)now - self->started : 0;
    double coverage = self->space != 0
        ? (double)self->covered * 100.0 / (double)self->space : 0.0;
    char summary[512];
    int written = snprintf(summary, sizeof(summary),
        "Scan elapsed: %llu seconds. Sent %llu SYN packets (%llu TX); received %llu"
        " replies; %llu unique responding endpoints (%llu open, %llu closed)."
        " Coverage: %llu of %llu addresses (%.1f%%).",
        elapsed, self->pkts, self->tx, self->rx, self->alive, self->open,
        self->closed, self->covered, self->space, coverage);
    if (written < 0 || (size_t)written >= sizeof(summary)) {
        PyErr_SetString(PyExc_RuntimeError, "failed to format scan statistics");
        return NULL;
    }
    return PyUnicode_FromStringAndSize(summary, written);
}

static PyMemberDef PySynBlastStats_members[] = {
    { "started", T_ULONGLONG, offsetof(PySynBlastStats, started), READONLY, "Start time as Unix seconds." },
    { "pkts", T_ULONGLONG, offsetof(PySynBlastStats, pkts), READONLY, "SYN packets sent." },
    { "open", T_ULONGLONG, offsetof(PySynBlastStats, open), READONLY, "Open endpoints." },
    { "closed", T_ULONGLONG, offsetof(PySynBlastStats, closed), READONLY, "Closed endpoints." },
    { "alive", T_ULONGLONG, offsetof(PySynBlastStats, alive), READONLY, "Unique responding endpoints." },
    { "tx", T_ULONGLONG, offsetof(PySynBlastStats, tx), READONLY, "Successful transmissions." },
    { "rx", T_ULONGLONG, offsetof(PySynBlastStats, rx), READONLY, "Received replies." },
    { "space", T_ULONGLONG, offsetof(PySynBlastStats, space), READONLY, "Total address space." },
    { "covered", T_ULONGLONG, offsetof(PySynBlastStats, covered), READONLY, "Covered addresses." },
    { NULL, 0, 0, 0, NULL }
};

static PyMethodDef PySynBlastStats_methods[] = {
    { "summary", (PyCFunction)PySynBlastStats_summary, METH_NOARGS,
      "Return a prose summary of this statistics snapshot." },
    { NULL, NULL, 0, NULL }
};

static void save_callback_error(PySynScanCtx *self)
{
    PyObject *type = NULL, *value = NULL, *traceback = NULL;
    PyErr_Fetch(&type, &value, &traceback);
    PyErr_NormalizeException(&type, &value, &traceback);
    PyObject *message = value ? PyObject_Str(value) : (type ? PyObject_Str(type) : NULL);
    const char *text = message ? PyUnicode_AsUTF8(message) : NULL;
    snprintf(self->callback_error, sizeof(self->callback_error), "%s",
             text ? text : "Python bucket callback failed");
    Py_XDECREF(message);
    Py_XDECREF(type);
    Py_XDECREF(value);
    Py_XDECREF(traceback);
    PyErr_Clear();
}

static uint32_t call_python_beol_cb(bucket_list_t *buckets, void *userdata)
{
    PySynScanCtx *self = userdata;
    if (self == NULL)
        return 1;

    PyGILState_STATE gil = PyGILState_Ensure();
    uint32_t ok = 0;
    json_value_t *array = json_value_new(JSON_VALUE_ARRAY, NULL);
    if (array == NULL || !picker_bucket_list_as_value(buckets, array)) {
        json_value_free(array);
        snprintf(self->callback_error, sizeof(self->callback_error),
                 "failed to serialize completed buckets");
        goto done;
    }
    char *json = json_value_to_json(array);
    json_value_free(array);
    if (json == NULL) {
        snprintf(self->callback_error, sizeof(self->callback_error),
                 "failed to serialize completed buckets");
        goto done;
    }

    PyObject *json_module = PyImport_ImportModule("json");
    PyObject *loads = json_module ? PyObject_GetAttrString(json_module, "loads") : NULL;
    PyObject *json_text = PyUnicode_FromString(json);
    PyObject *bucket_list = (loads && json_text)
        ? PyObject_CallFunctionObjArgs(loads, json_text, NULL) : NULL;
    PyObject *result = bucket_list
        ? PyObject_CallMethod((PyObject *)self, "beol_cb", "O", bucket_list) : NULL;
    free(json);
    Py_XDECREF(bucket_list);
    Py_XDECREF(json_text);
    Py_XDECREF(loads);
    Py_XDECREF(json_module);

    if (PyErr_Occurred()) {
        Py_XDECREF(result);
        save_callback_error(self);
        goto done;
    }
    if (result == NULL) {
        save_callback_error(self);
        goto done;
    }
    Py_DECREF(result);
    ok = 1;

done:
    PyGILState_Release(gil);
    return ok;
}

static int PySynScanCtx_init(PySynScanCtx *self, PyObject *args, PyObject *kwargs)
{
    const char *cidr = "10.4.81.0/24";
    const char *key = "yomomma-needs-a-big-boy";
    PyObject *ports = Py_None;
    unsigned int source_port = 8080, pps = 1000, tick_ms = 100;
    unsigned int bucket_width = 0, cooldown_ms = 0;
    static char *kwlist[] = {
        "cidr", "ports", "source_port", "pps", "tick_ms",
        "bucket_width", "cooldown_ms", "key", NULL
    };

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|sOIIIIIs:SynBlast", kwlist,
            &cidr, &ports, &source_port, &pps, &tick_ms,
            &bucket_width, &cooldown_ms, &key))
        return -1;
    if (source_port > UINT16_MAX) {
        PyErr_SetString(PyExc_ValueError, "source_port must be between 0 and 65535");
        return -1;
    }
    PyObject *new_cidr = PyUnicode_FromString(cidr);
    PyObject *new_key = PyBytes_FromString(key);
    PyObject *new_ports = ports == Py_None ? Py_BuildValue("(i)", 3389) : PySequence_Tuple(ports);
    if (new_cidr == NULL || new_key == NULL || new_ports == NULL) {
        Py_XDECREF(new_cidr);
        Py_XDECREF(new_key);
        Py_XDECREF(new_ports);
        return -1;
    }

    Py_XSETREF(self->cidr, new_cidr);
    Py_XSETREF(self->key, new_key);
    Py_XSETREF(self->ports, new_ports);
    self->source_port = source_port;
    self->pps = pps;
    self->tick_ms = tick_ms;
    self->bucket_width = bucket_width;
    self->cooldown_ms = cooldown_ms;
    self->callback_error[0] = '\0';
    return 0;
}

static PyObject *PySynScanCtx_new(PyTypeObject *type, PyObject *args, PyObject *kwargs)
{
    PySynScanCtx *self = (PySynScanCtx *)type->tp_alloc(type, 0);
    if (self != NULL) {
        self->cidr = NULL;
        self->ports = NULL;
        self->key = NULL;
        self->source_port = 0;
        self->pps = 0;
        self->tick_ms = 0;
        self->bucket_width = 0;
        self->cooldown_ms = 0;
        self->ctx = NULL;
        self->stopped = 0;
        self->callback_error[0] = '\0';
    }
    (void)args;
    (void)kwargs;
    return (PyObject *)self;
}

/* Keep native waits short so CPython gets a chance to dispatch pending signals. */
static int wait_handle_with_signals(PySynScanCtx *self, HANDLE handle, DWORD timeout_ms)
{
    const ULONGLONG started = GetTickCount64();
    for (;;) {
        DWORD slice_ms = 100;
        if (timeout_ms != INFINITE) {
            ULONGLONG elapsed = GetTickCount64() - started;
            if (elapsed >= timeout_ms)
                slice_ms = 0;
            else if (timeout_ms - elapsed < slice_ms)
                slice_ms = (DWORD)(timeout_ms - elapsed);
        }

        DWORD result;
        Py_BEGIN_ALLOW_THREADS
        result = WaitForSingleObject(handle, slice_ms);
        Py_END_ALLOW_THREADS

        if (result == WAIT_OBJECT_0)
            return 0;
        if (result == WAIT_FAILED) {
            PyErr_SetFromWindowsErr(0);
            return -1;
        }
        if (result != WAIT_TIMEOUT) {
            PyErr_SetString(PyExc_RuntimeError, "unexpected result while waiting for scanner");
            return -1;
        }

        if (PyErr_CheckSignals() < 0)
            return -1;
        /* A Python signal handler may have stopped and joined the scanner. */
        if (self->stopped)
            return 0;
        if (timeout_ms != INFINITE && GetTickCount64() - started >= timeout_ms)
            return 1;
    }
}

static int wait_delay_with_signals(PySynScanCtx *self, DWORD delay_ms)
{
    DWORD elapsed = 0;
    while (elapsed < delay_ms) {
        DWORD slice_ms = delay_ms - elapsed < 100 ? delay_ms - elapsed : 100;
        Py_BEGIN_ALLOW_THREADS
        Sleep(slice_ms);
        Py_END_ALLOW_THREADS
        elapsed += slice_ms;

        if (PyErr_CheckSignals() < 0)
            return -1;
        if (self->stopped)
            return 0;
    }
    return 0;
}

static int wait_ctx(PySynScanCtx *self, SynScanWaitableComponent component,
                    DWORD timeout_ms, DWORD drain_ms)
{
    syn_scan_ctx_t *ctx = self->ctx;
    HANDLE handle;
    int rc;

    if (self->stopped)
        return 0;

    switch (component) {
        case SYN_SCAN_WAIT_QUIT:
            handle = ctx->quit.event;
            return wait_handle_with_signals(self, handle, timeout_ms);
        case SYN_SCAN_WAIT_TX:
            handle = ctx->txth;
            return wait_handle_with_signals(self, handle, timeout_ms);
        case SYN_SCAN_WAIT_RX:
            handle = ctx->rxth;
            return wait_handle_with_signals(self, handle, timeout_ms);
        case SYN_SCAN_WAIT_ALL:
            rc = wait_handle_with_signals(self, ctx->quit.event, timeout_ms);
            if (rc != 0 || self->stopped)
                return rc;

            info("%sQuit triggered (reason=%s): %s%s", ANSI_YELLOW,
                syn_ctx_quit_reason_to_string(ctx->quit.reason),
                ctx->quit.msg ? ctx->quit.msg : "", ANSI_RESET);
            SetEvent(ctx->tx_stop);
            /* Wake TX if picker_pick() is waiting for a cooled-down bucket. */
            picker_stop(&ctx->picker);
            rc = wait_handle_with_signals(self, ctx->txth, timeout_ms);
            if (rc != 0 || self->stopped)
                return rc;

            if (drain_ms > 0 && ctx->quit.reason == SYN_SCAN_QUIT_TX_FINISHED) {
                info("Waiting %lums for in-flight replies...", drain_ms);
                rc = wait_delay_with_signals(self, drain_ms);
                if (rc != 0 || self->stopped)
                    return rc;
            }

            SetEvent(ctx->rx_stop);
            return wait_handle_with_signals(self, ctx->rxth, timeout_ms);
        default:
            return 1;
    }
}

static PyObject *PySynScanCtx_start(PySynScanCtx *self, PyObject *Py_UNUSED(ignored))
{
    if (self->ctx != NULL) {
        Py_INCREF(self);
        return (PyObject *)self;
    }

    const char *cidr = PyUnicode_AsUTF8(self->cidr);
    if (cidr == NULL)
        return NULL;
    cidr_range_t range;
    if (!parse_cidr(&range, (char *)cidr)) {
        PyErr_SetString(PyExc_ValueError, "invalid CIDR");
        return NULL;
    }
    uint32_t width = self->bucket_width
        ? self->bucket_width : 1u << ((32u - range.prefix) / 2u);
    uint32_t cooldown = self->cooldown_ms
        ? self->cooldown_ms
        : (uint32_t)(((uint64_t)width * 5000u + 255u) / 256u);

    u16_list_t ports = {0};
    u16_list_t *ports_p = &ports;
    if (u16_list_inits(&ports, 4) != 0) {
        PyErr_NoMemory();
        return NULL;
    }
    PyObject *fast_ports = PySequence_Fast(self->ports, "ports must be a sequence of integers");
    if (fast_ports == NULL) {
        u16_list_frees(&ports);
        return NULL;
    }
    int ports_ok = 1;
    for (Py_ssize_t i = 0; i < PySequence_Fast_GET_SIZE(fast_ports); ++i) {
        unsigned long port = PyLong_AsUnsignedLong(PySequence_Fast_GET_ITEM(fast_ports, i));
        if (PyErr_Occurred() || port == 0 || port > UINT16_MAX ||
            u16_list_push(&ports_p, (uint16_t)port) != 0) {
            ports_ok = 0;
            if (!PyErr_Occurred())
                PyErr_SetString(PyExc_ValueError, "ports must contain integers from 1 to 65535");
            break;
        }
    }
    Py_DECREF(fast_ports);
    if (!ports_ok) {
        u16_list_frees(&ports);
        return NULL;
    }

    struct route_t route;
    if (!route_load(&route)) {
        u16_list_frees(&ports);
        PyErr_SetString(PyExc_RuntimeError, "no active Ethernet route with a reachable gateway");
        return NULL;
    }
    const uint8_t *key = (const uint8_t *)PyBytes_AS_STRING(self->key);
    syn_scan_options_t packet_cfg;
    syn_options_init(&packet_cfg, &route, (uint16_t)self->source_port,
                     key, (size_t)PyBytes_GET_SIZE(self->key));
    PyObject *beol_method = PyObject_GetAttrString((PyObject *)self, "beol_cb");
    if (beol_method == NULL) {
        u16_list_frees(&ports);
        return NULL;
    }
    int has_beol_override = !PyCFunction_Check(beol_method) ||
        PyCFunction_GET_FUNCTION(beol_method) != (PyCFunction)PySynScanCtx_beol_cb;
    Py_DECREF(beol_method);
    struct picker_settings picker_cfg;
    picker_cfg.cidr = (char *)cidr;
    picker_cfg.bucket_width = width;
    picker_cfg.cooldown = cooldown;
    picker_cfg.flags = PICKER_FLAG_NONE;
    picker_cfg.ports = &ports;
    picker_cfg.beol_cb = has_beol_override ? call_python_beol_cb : NULL;
    picker_cfg.beol_userdata = has_beol_override ? self : NULL;
    syn_scan_settings_t settings;
    settings.pps = self->pps;
    settings.tick_ms = self->tick_ms;

    syn_scan_ctx_t *ctx = PyMem_Malloc(sizeof(*ctx));
    if (ctx == NULL) {
        u16_list_frees(&ports);
        return PyErr_NoMemory();
    }
    if (syn_scan_init_ctx(ctx, &picker_cfg, &packet_cfg, &settings) != 0) {
        u16_list_frees(&ports);
        PyMem_Free(ctx);
        PyErr_SetString(PyExc_RuntimeError, "failed to initialize scanner context");
        return NULL;
    }
    u16_list_frees(&ports);
    self->ctx = ctx;
    self->stopped = 0;
    Py_INCREF(self);
    return (PyObject *)self;
}

static PyObject *PySynScanCtx_wait(PySynScanCtx *self, PyObject *args, PyObject *kwargs)
{
    unsigned int component = SYN_SCAN_WAIT_ALL;
    unsigned int timeout_ms = INFINITE;
    unsigned int drain_ms = 0;
    static char *kwlist[] = { "component", "timeout_ms", "drain_ms", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|III:wait", kwlist,
            &component, &timeout_ms, &drain_ms))
        return NULL;
    if (self->ctx == NULL) {
        PyErr_SetString(PyExc_RuntimeError, "call start() before wait()");
        return NULL;
    }
    if (component > SYN_SCAN_WAIT_ALL) {
        PyErr_SetString(PyExc_ValueError, "invalid wait component");
        return NULL;
    }
    if (wait_ctx(self, (SynScanWaitableComponent)component, timeout_ms, drain_ms) != 0) {
        PyErr_SetString(PyExc_TimeoutError, "scanner wait timed out");
        return NULL;
    }
    if (component == SYN_SCAN_WAIT_ALL)
        self->stopped = 1;
    if (picker_get_error(&self->ctx->picker) == PICKER_ERROR_BEOL_CALLBACK) {
        PyErr_SetString(PyExc_RuntimeError,
            self->callback_error[0] ? self->callback_error : "Python bucket callback failed");
        return NULL;
    }
    Py_RETURN_NONE;
}

static PyObject *PySynScanCtx_stop(PySynScanCtx *self, PyObject *args, PyObject *kwargs)
{
    int reason = SYN_SCAN_QUIT_CTRL_C;
    const char *message = "Stopped from Python";
    static char *kwlist[] = { "reason", "message", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|is:stop", kwlist,
            &reason, &message))
        return NULL;
    if (self->ctx == NULL) {
        PyErr_SetString(PyExc_RuntimeError, "call start() before stop()");
        return NULL;
    }
    if (reason < SYN_SCAN_QUIT_RX_DIED || reason > SYN_SCAN_QUIT_TX_FINISHED) {
        PyErr_SetString(PyExc_ValueError, "invalid quit reason");
        return NULL;
    }
    if (!self->stopped) {
        syn_scan_trigger_quit(self->ctx, (syn_scan_quit_reason_t)reason, "%s", message);
        if (wait_ctx(self, SYN_SCAN_WAIT_ALL, INFINITE, 0) != 0) {
            PyErr_SetString(PyExc_RuntimeError, "failed while stopping scanner");
            return NULL;
        }
        self->stopped = 1;
    }
    if (picker_get_error(&self->ctx->picker) == PICKER_ERROR_BEOL_CALLBACK) {
        PyErr_SetString(PyExc_RuntimeError,
            self->callback_error[0] ? self->callback_error : "Python bucket callback failed");
        return NULL;
    }
    Py_RETURN_NONE;
}

static PyObject *PySynScanCtx_next_host(PySynScanCtx *self, PyObject *args, PyObject *kwargs)
{
    const char *which = "alive";
    static char *kwlist[] = { "which", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|s:next_host", kwlist, &which))
        return NULL;
    if (self->ctx == NULL) {
        PyErr_SetString(PyExc_RuntimeError, "call start() before next_host()");
        return NULL;
    }
    scan_target_list_t *list;
    if (strcmp(which, "alive") == 0)
        list = &self->ctx->alive;
    else if (strcmp(which, "open") == 0)
        list = &self->ctx->open;
    else {
        PyErr_SetString(PyExc_ValueError, "which must be 'alive' or 'open'");
        return NULL;
    }
    scan_target_t target;
    AcquireSRWLockExclusive(&self->ctx->lock);
    int popped = scl_pop(list, &target);
    ReleaseSRWLockExclusive(&self->ctx->lock);
    if (popped != 0)
        Py_RETURN_NONE;

    char ip[INET_ADDRSTRLEN];
    if (inet_ntop(AF_INET, target.ip, ip, sizeof(ip)) == NULL)
        return PyErr_SetFromWindowsErr(0);
    return Py_BuildValue("(sI)", ip, (unsigned int)target.port);
}

static PyObject *PySynScanCtx_stats(PySynScanCtx *self,
                                    PyObject *Py_UNUSED(ignored))
{
    if (self->ctx == NULL) {
        PyErr_SetString(PyExc_RuntimeError, "call start() before stats()");
        return NULL;
    }

    const SynScanStats *src = &self->ctx->stats;
    PySynBlastStats *snapshot = PyObject_New(PySynBlastStats, &SynBlastStatsType);
    if (snapshot == NULL)
        return NULL;

    snapshot->started = (unsigned long long)atomic_load_explicit(&src->started, memory_order_relaxed);
    snapshot->pkts = (unsigned long long)atomic_load_explicit(&src->pkts, memory_order_relaxed);
    snapshot->open = (unsigned long long)atomic_load_explicit(&src->open, memory_order_relaxed);
    snapshot->closed = (unsigned long long)atomic_load_explicit(&src->closed, memory_order_relaxed);
    snapshot->alive = (unsigned long long)atomic_load_explicit(&src->alive, memory_order_relaxed);
    snapshot->tx = (unsigned long long)atomic_load_explicit(&src->tx, memory_order_relaxed);
    snapshot->rx = (unsigned long long)atomic_load_explicit(&src->rx, memory_order_relaxed);
    snapshot->space = (unsigned long long)atomic_load_explicit(&src->space, memory_order_relaxed);
    snapshot->covered = (unsigned long long)atomic_load_explicit(&src->covered, memory_order_relaxed);
    return (PyObject *)snapshot;
}

static PyObject *PySynScanCtx_get_pps(PySynScanCtx *self,
                                      PyObject *Py_UNUSED(ignored))
{
    if (self->ctx == NULL) {
        PyErr_SetString(PyExc_RuntimeError, "call start() before get_pps()");
        return NULL;
    }
    return PyLong_FromUnsignedLongLong(
        (unsigned long long)rate_throttle_get_epps(&self->ctx->rate));
}

static PyObject *PySynScanCtx_beol_cb(PySynScanCtx *self, PyObject *buckets)
{
    (void)self;
    (void)buckets;
    Py_RETURN_NONE;
}

static PyObject *PySynScanCtx_set_logging_off(PySynScanCtx *self,
                                              PyObject *Py_UNUSED(ignored))
{
    (void)self;
    return PyLong_FromLong((long)log_set_off());
}

static void PySynScanCtx_dealloc(PySynScanCtx *self)
{
    if (self->ctx != NULL) {
        if (!self->stopped) {
            syn_scan_trigger_quit(self->ctx, SYN_SCAN_QUIT_CTRL_C, "%s", "Python context deallocated");
            wait_ctx(self, SYN_SCAN_WAIT_ALL, INFINITE, 0);
        }
        syn_scan_ctx_clear(self->ctx);
        PyMem_Free(self->ctx);
    }
    Py_XDECREF(self->cidr);
    Py_XDECREF(self->ports);
    Py_XDECREF(self->key);
    Py_TYPE(self)->tp_free((PyObject *)self);
}

static PyMethodDef PySynScanCtx_methods[] = {
    { "start", (PyCFunction)PySynScanCtx_start, METH_NOARGS,
      "Start the scanner and its TX/RX threads; return self." },
    { "wait", (PyCFunction)(void(*)(void))PySynScanCtx_wait, METH_VARARGS | METH_KEYWORDS,
      "Wait for a scanner component." },
    { "stop", (PyCFunction)(void(*)(void))PySynScanCtx_stop, METH_VARARGS | METH_KEYWORDS,
      "Trigger quit and wait for TX/RX to stop." },
    { "next_host", (PyCFunction)(void(*)(void))PySynScanCtx_next_host, METH_VARARGS | METH_KEYWORDS,
      "Pop the newest alive or open host as (ip, port), or None." },
    { "stats", (PyCFunction)PySynScanCtx_stats, METH_NOARGS,
      "Return a snapshot of scanner statistics." },
    { "get_pps", (PyCFunction)PySynScanCtx_get_pps, METH_NOARGS,
      "Return the measured effective packet rate." },
    { "beol_cb", (PyCFunction)PySynScanCtx_beol_cb, METH_O,
      "Called with a list of serialized buckets when each bucket is exhausted." },
    { "set_logging_off", (PyCFunction)PySynScanCtx_set_logging_off, METH_NOARGS,
      "Disable native logging and return the previous log level." },
    { NULL, NULL, 0, NULL }
};

static PyTypeObject SynScanCtxType = {
    PyVarObject_HEAD_INIT(NULL, 0)
};

static PyTypeObject SynBlastStatsType = {
    PyVarObject_HEAD_INIT(NULL, 0)
};

static PyModuleDef synblast_module = {
    PyModuleDef_HEAD_INIT,
    .m_name = "synblast",
    .m_doc = "Python bindings for the SYN scanner.",
    .m_size = -1
};

PyMODINIT_FUNC PyInit_synblast(void)
{
    logging_init();
    SynBlastStatsType.tp_name = "synblast.SynBlastStats";
    SynBlastStatsType.tp_basicsize = sizeof(PySynBlastStats);
    SynBlastStatsType.tp_flags = Py_TPFLAGS_DEFAULT;
    SynBlastStatsType.tp_new = PyType_GenericNew;
    SynBlastStatsType.tp_members = PySynBlastStats_members;
    SynBlastStatsType.tp_methods = PySynBlastStats_methods;
    SynBlastStatsType.tp_doc = "Snapshot of SYN scan statistics.";
    if (PyType_Ready(&SynBlastStatsType) < 0)
        return NULL;

    SynScanCtxType.tp_name = "synblast.SynBlast";
    SynScanCtxType.tp_basicsize = sizeof(PySynScanCtx);
    SynScanCtxType.tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE;
    SynScanCtxType.tp_new = PySynScanCtx_new;
    SynScanCtxType.tp_init = (initproc)PySynScanCtx_init;
    SynScanCtxType.tp_dealloc = (destructor)PySynScanCtx_dealloc;
    SynScanCtxType.tp_methods = PySynScanCtx_methods;
    SynScanCtxType.tp_doc = "A SYN scan context.";
    if (PyType_Ready(&SynScanCtxType) < 0)
        return NULL;
    PyObject *module = PyModule_Create(&synblast_module);
    if (module == NULL)
        return NULL;
    Py_INCREF(&SynBlastStatsType);
    if (PyModule_AddObject(module, "SynBlastStats", (PyObject *)&SynBlastStatsType) < 0) {
        Py_DECREF(&SynBlastStatsType);
        Py_DECREF(module);
        return NULL;
    }
    Py_INCREF(&SynScanCtxType);
    if (PyModule_AddObject(module, "SynBlast", (PyObject *)&SynScanCtxType) < 0) {
        Py_DECREF(&SynScanCtxType);
        Py_DECREF(module);
        return NULL;
    }
    if (PyModule_AddIntConstant(module, "WAIT_QUIT", SYN_SCAN_WAIT_QUIT) < 0 ||
        PyModule_AddIntConstant(module, "WAIT_TX", SYN_SCAN_WAIT_TX) < 0 ||
        PyModule_AddIntConstant(module, "WAIT_RX", SYN_SCAN_WAIT_RX) < 0 ||
        PyModule_AddIntConstant(module, "WAIT_ALL", SYN_SCAN_WAIT_ALL) < 0 ||
        PyModule_AddIntConstant(module, "QUIT_RX_DIED", SYN_SCAN_QUIT_RX_DIED) < 0 ||
        PyModule_AddIntConstant(module, "QUIT_TX_DIED", SYN_SCAN_QUIT_TX_DIED) < 0 ||
        PyModule_AddIntConstant(module, "QUIT_CTRL_C", SYN_SCAN_QUIT_CTRL_C) < 0 ||
        PyModule_AddIntConstant(module, "QUIT_PICKER_ERROR_OCCURED", SYN_SCAN_QUIT_PICKER_ERROR_OCCURED) < 0 ||
        PyModule_AddIntConstant(module, "QUIT_TX_FINISHED", SYN_SCAN_QUIT_TX_FINISHED) < 0) {
        Py_DECREF(module);
        return NULL;
    }
    return module;
}
