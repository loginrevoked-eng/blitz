#define PY_SSIZE_T_CLEAN
#include <Python.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct ScannerHandle ScannerHandle;
extern ScannerHandle *syn_scanner_start(const char *, const uint16_t *, uint32_t,
    uint16_t, const uint8_t *, size_t, uint32_t, uint32_t, uint32_t, int);
extern void syn_scanner_wait(ScannerHandle *);
extern void syn_scanner_stop(ScannerHandle *);
extern uint32_t syn_scanner_result_count(ScannerHandle *, int);
extern int syn_scanner_result_at(ScannerHandle *, int, uint32_t, uint8_t[4], uint16_t *);
extern int syn_scanner_total_packets(ScannerHandle *);
extern void syn_scanner_free(ScannerHandle *);

typedef struct {
    PyObject_HEAD
    char *cidr;
    uint16_t *ports;
    uint32_t port_count;
    uint16_t source_port;
    uint8_t *sequence_key;
    size_t sequence_key_len;
    uint32_t pps;
    uint32_t bucket_width;
    uint32_t cooldown_ms;
    int exclude_private;
    ScannerHandle *handle;
} PyScanner;

static PyObject *Scanner_new(PyTypeObject *type, PyObject *args, PyObject *kwargs)
{
    (void)args;
    (void)kwargs;
    PyScanner *self = (PyScanner *)type->tp_alloc(type, 0);
    if (self) {
        self->cidr = NULL;
        self->ports = NULL;
        self->sequence_key = NULL;
        self->handle = NULL;
        self->port_count = 0;
        self->sequence_key_len = 0;
    }
    return (PyObject *)self;
}

static int Scanner_init(PyScanner *self, PyObject *args, PyObject *kwargs)
{
    if (self->handle) {
        PyErr_SetString(PyExc_RuntimeError, "cannot reconfigure a started scanner");
        return -1;
    }
    const char *cidr;
    PyObject *ports_obj;
    PyObject *key_obj;
    unsigned long source_port;
    unsigned long pps = 100;
    unsigned long bucket_width = 65535;
    unsigned long cooldown_ms = 20;
    int exclude_private = 0;
    static char *kwlist[] = {
        "cidr", "ports", "source_port", "sequence_key",
        "packets_per_second", "bucket_width", "cooldown_ms",
        "exclude_private", NULL
    };

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "sOkO|kkkp:Scanner", kwlist,
            &cidr, &ports_obj, &source_port, &key_obj,
            &pps, &bucket_width, &cooldown_ms, &exclude_private))
        return -1;
    if (source_port == 0 || source_port > 65535 || pps == 0 || pps > UINT32_MAX ||
        bucket_width == 0 || bucket_width > UINT32_MAX || cooldown_ms > UINT32_MAX) {
        PyErr_SetString(PyExc_ValueError, "port, rate, bucket width, or cooldown is out of range");
        return -1;
    }
    if (!PyBytes_Check(key_obj) || PyBytes_GET_SIZE(key_obj) == 0) {
        PyErr_SetString(PyExc_TypeError, "sequence_key must be non-empty bytes");
        return -1;
    }

    PyObject *ports_seq = PySequence_Fast(ports_obj, "ports must be an iterable of integers");
    if (!ports_seq) return -1;
    Py_ssize_t nports = PySequence_Fast_GET_SIZE(ports_seq);
    if (nports == 0 || (uint64_t)nports > UINT32_MAX) {
        Py_DECREF(ports_seq);
        PyErr_SetString(PyExc_ValueError, "ports must contain at least one port");
        return -1;
    }

    uint16_t *port_values = PyMem_Malloc((size_t)nports * sizeof(*port_values));
    char *cidr_copy = PyMem_Malloc(strlen(cidr) + 1);
    Py_ssize_t key_len = PyBytes_GET_SIZE(key_obj);
    uint8_t *key_copy = PyMem_Malloc((size_t)key_len);
    if (!port_values || !cidr_copy || !key_copy) {
        PyMem_Free(port_values);
        PyMem_Free(cidr_copy);
        PyMem_Free(key_copy);
        Py_DECREF(ports_seq);
        PyErr_NoMemory();
        return -1;
    }

    int valid = 1;
    for (Py_ssize_t i = 0; i < nports; ++i) {
        long port = PyLong_AsLong(PySequence_Fast_GET_ITEM(ports_seq, i));
        if (PyErr_Occurred()) {
            valid = 0;
            break;
        }
        if (port < 1 || port > 65535) {
            PyErr_SetString(PyExc_ValueError, "ports must be from 1 through 65535");
            valid = 0;
            break;
        }
        port_values[i] = (uint16_t)port;
    }
    Py_DECREF(ports_seq);
    if (!valid) {
        PyMem_Free(port_values);
        PyMem_Free(cidr_copy);
        PyMem_Free(key_copy);
        return -1;
    }

    memcpy(cidr_copy, cidr, strlen(cidr) + 1);
    memcpy(key_copy, PyBytes_AS_STRING(key_obj), (size_t)key_len);
    PyMem_Free(self->cidr);
    PyMem_Free(self->ports);
    PyMem_Free(self->sequence_key);
    self->cidr = cidr_copy;
    self->ports = port_values;
    self->port_count = (uint32_t)nports;
    self->source_port = (uint16_t)source_port;
    self->sequence_key = key_copy;
    self->sequence_key_len = (size_t)key_len;
    self->pps = (uint32_t)pps;
    self->bucket_width = (uint32_t)bucket_width;
    self->cooldown_ms = (uint32_t)cooldown_ms;
    self->exclude_private = exclude_private;
    return 0;
}

static int require_handle(PyScanner *self)
{
    if (!self->handle) {
        PyErr_SetString(PyExc_RuntimeError, "call start() before using this method");
        return 0;
    }
    return 1;
}

static PyObject *Scanner_start(PyScanner *self, PyObject *Py_UNUSED(ignored))
{
    if (self->handle) {
        PyErr_SetString(PyExc_RuntimeError, "scanner has already been started");
        return NULL;
    }
    self->handle = syn_scanner_start(self->cidr, self->ports, self->port_count,
        self->source_port, self->sequence_key, self->sequence_key_len,
        self->pps, self->bucket_width, self->cooldown_ms, self->exclude_private);
    if (!self->handle) {
        PyErr_SetString(PyExc_RuntimeError, "native scanner initialization failed");
        return NULL;
    }
    Py_INCREF(self);
    return (PyObject *)self;
}

static PyObject *Scanner_wait(PyScanner *self, PyObject *Py_UNUSED(ignored))
{
    if (!require_handle(self)) return NULL;
    ScannerHandle *handle = self->handle;
    Py_BEGIN_ALLOW_THREADS
    syn_scanner_wait(handle);
    Py_END_ALLOW_THREADS
    Py_INCREF(self);
    return (PyObject *)self;
}

static PyObject *Scanner_stop(PyScanner *self, PyObject *Py_UNUSED(ignored))
{
    if (!self->handle) Py_RETURN_NONE;
    ScannerHandle *handle = self->handle;
    Py_BEGIN_ALLOW_THREADS
    syn_scanner_stop(handle);
    Py_END_ALLOW_THREADS
    Py_INCREF(self);
    return (PyObject *)self;
}

static PyObject *Scanner_results(PyScanner *self, PyObject *args, PyObject *kwargs)
{
    int open_only = 0;
    static char *kwlist[] = { "open_only", NULL };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|p:results", kwlist, &open_only))
        return NULL;
    if (!require_handle(self)) return NULL;
    uint32_t count = syn_scanner_result_count(self->handle, open_only);
    PyObject *results = PyList_New(0);
    if (!results) return NULL;
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t ip[4];
        uint16_t port;
        if (!syn_scanner_result_at(self->handle, open_only, i, ip, &port)) continue;
        char ip_text[16];
        PyOS_snprintf(ip_text, sizeof(ip_text), "%u.%u.%u.%u",
            (unsigned)ip[0], (unsigned)ip[1], (unsigned)ip[2], (unsigned)ip[3]);
        PyObject *entry = Py_BuildValue("(sI)", ip_text, (unsigned)port);
        if (!entry || PyList_Append(results, entry) < 0) {
            Py_XDECREF(entry);
            Py_DECREF(results);
            return NULL;
        }
        Py_DECREF(entry);
    }
    return results;
}

static PyObject *Scanner_close(PyScanner *self, PyObject *Py_UNUSED(ignored))
{
    if (self->handle) {
        ScannerHandle *handle = self->handle;
        self->handle = NULL;
        Py_BEGIN_ALLOW_THREADS
        syn_scanner_free(handle);
        Py_END_ALLOW_THREADS
    }
    Py_RETURN_NONE;
}

static PyObject *Scanner_enter(PyScanner *self, PyObject *Py_UNUSED(ignored))
{
    if (!self->handle) {
        PyObject *started = Scanner_start(self, NULL);
        if (!started) return NULL;
        Py_DECREF(started);
    }
    Py_INCREF(self);
    return (PyObject *)self;
}

static PyObject *Scanner_exit(PyScanner *self, PyObject *args)
{
    PyObject *exc_type = Py_None, *exc = Py_None, *traceback = Py_None;
    if (!PyArg_ParseTuple(args, "|OOO:__exit__", &exc_type, &exc, &traceback))
        return NULL;
    (void)exc_type;
    (void)exc;
    (void)traceback;
    PyObject *closed = Scanner_close(self, NULL);
    Py_XDECREF(closed);
    Py_RETURN_FALSE;
}

static PyObject *Scanner_total_packets(PyScanner *self, void *closure)
{
    (void)closure;
    if (!require_handle(self)) return NULL;
    return PyLong_FromLong(syn_scanner_total_packets(self->handle));
}

static void Scanner_dealloc(PyScanner *self)
{
    if (self->handle) syn_scanner_free(self->handle);
    PyMem_Free(self->cidr);
    PyMem_Free(self->ports);
    PyMem_Free(self->sequence_key);
    Py_TYPE(self)->tp_free((PyObject *)self);
}

static PyMethodDef Scanner_methods[] = {
    { "start", (PyCFunction)Scanner_start, METH_NOARGS, "Start scanning." },
    { "wait", (PyCFunction)Scanner_wait, METH_NOARGS, "Wait for scanning to finish." },
    { "stop", (PyCFunction)Scanner_stop, METH_NOARGS, "Stop scanning." },
    { "results", (PyCFunction)Scanner_results, METH_VARARGS | METH_KEYWORDS, "Return scan results." },
    { "close", (PyCFunction)Scanner_close, METH_NOARGS, "Stop and release the scanner." },
    { "__enter__", (PyCFunction)Scanner_enter, METH_NOARGS, "Start and enter a scanner context." },
    { "__exit__", (PyCFunction)Scanner_exit, METH_VARARGS, "Stop and leave a scanner context." },
    { NULL, NULL, 0, NULL }
};

static PyGetSetDef Scanner_getset[] = {
    { "total_packets", (getter)Scanner_total_packets, NULL, "Number of SYN packets sent.", NULL },
    { NULL, NULL, NULL, NULL, NULL }
};

static PyTypeObject ScannerType = {
    PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "pyext.Scanner",
    .tp_doc = "Configurable native SYN scanner.",
    .tp_basicsize = sizeof(PyScanner),
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE,
    .tp_new = Scanner_new,
    .tp_init = (initproc)Scanner_init,
    .tp_dealloc = (destructor)Scanner_dealloc,
    .tp_methods = Scanner_methods,
    .tp_getset = Scanner_getset,
};

static PyModuleDef scanner_module = {
    PyModuleDef_HEAD_INIT,
    .m_name = "_scanner",
    .m_doc = "Native scanner extension.",
    .m_size = -1,
};

PyMODINIT_FUNC PyInit__scanner(void)
{
    if (PyType_Ready(&ScannerType) < 0) return NULL;
    PyObject *module = PyModule_Create(&scanner_module);
    if (!module) return NULL;
    Py_INCREF(&ScannerType);
    if (PyModule_AddObject(module, "Scanner", (PyObject *)&ScannerType) < 0) {
        Py_DECREF(&ScannerType);
        Py_DECREF(module);
        return NULL;
    }
    return module;
}
