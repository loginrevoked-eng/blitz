#include "pvtable.h"

int plugin_vtable_is_valid(const plugin_vtable_t *vtable)
{
    if (!vtable || vtable->abi_version != PLUGIN_VTABLE_ABI_VERSION ||
        vtable->struct_size < sizeof(*vtable))
        return 0;

    return vtable->init && vtable->portrule && vtable->action && vtable->close;
}
