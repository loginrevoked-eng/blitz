#ifndef MOOLAHCLI_GETTERS_H
#define MOOLAHCLI_GETTERS_H

#include "value.h"

/* Typed getters return a neutral value when passed NULL or a different kind.
 * Use MoolahValueGetKind to check the kind when that distinction matters. */
MoolahValueKind MoolahValueGetKind(const MoolahValue *value);
MoolahBool MoolahValueGetBool(const MoolahValue *value);
int MoolahValueGetInt(const MoolahValue *value);
long MoolahValueGetLong(const MoolahValue *value);
double MoolahValueGetDouble(const MoolahValue *value);
const char *MoolahValueGetString(const MoolahValue *value);
void *MoolahValueGetPointer(const MoolahValue *value);
const MoolahValueNode *MoolahValueGetList(const MoolahValue *value);
int MoolahValueIsNull(const MoolahValue *value);
int MoolahValueIsUnknown(const MoolahValue *value);

#endif
