#include "getters.h"

MoolahValueKind MoolahValueGetKind(const MoolahValue *value)
{
    return value ? value->kind : MOOLAH_VALUE_UNKNOWN;
}

MoolahBool MoolahValueGetBool(const MoolahValue *value)
{
    return value && value->kind == MOOLAH_VALUE_BOOL ? value->b : MOOLAH_FALSE;
}

int MoolahValueGetInt(const MoolahValue *value)
{
    return value && value->kind == MOOLAH_VALUE_INT ? value->i : 0;
}

long MoolahValueGetLong(const MoolahValue *value)
{
    return value && value->kind == MOOLAH_VALUE_LONG ? value->l : 0L;
}

double MoolahValueGetDouble(const MoolahValue *value)
{
    return value && value->kind == MOOLAH_VALUE_DOUBLE ? value->d : 0.0;
}

const char *MoolahValueGetString(const MoolahValue *value)
{
    return value && value->kind == MOOLAH_VALUE_STRING ? value->s : NULL;
}

void *MoolahValueGetPointer(const MoolahValue *value)
{
    return value && value->kind == MOOLAH_VALUE_POINTER ? value->p : NULL;
}

const MoolahValueNode *MoolahValueGetList(const MoolahValue *value)
{
    return value && value->kind == MOOLAH_VALUE_LIST ? value->list : NULL;
}

int MoolahValueIsNull(const MoolahValue *value)
{
    return value && value->kind == MOOLAH_VALUE_NULL;
}

int MoolahValueIsUnknown(const MoolahValue *value)
{
    return !value || value->kind == MOOLAH_VALUE_UNKNOWN;
}
