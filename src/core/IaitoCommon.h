/** \file IaitoCommon.h
 * This file contains any definition that is useful in the whole project.
 * For example, it may contain custom types (RVA, ut64), list iterators, etc.
 */
#ifndef IAITOCORE_H
#define IAITOCORE_H

#include "common/Radare2Compat.h"
#include "IaitoTypes.h"

// Workaround for compile errors on Windows
#ifdef Q_OS_WIN
#undef min
#undef max
#endif // Q_OS_WIN

// radare2 list iteration macros
#define IaitoRListForeach(list, it, type, x) \
    if (list) \
        for (it = list->head; it && ((x = static_cast<type *>(it->data))); it = it->n)

#define IaitoRVectorForeach(vec, it, type) \
    if ((vec) && (vec)->a) \
        for (it = (type *) (vec)->a; \
             (char *) it != (char *) (vec)->a + ((vec)->len * (vec)->elem_size); \
             it = (type *) ((char *) it + (vec)->elem_size))

#endif // IAITOCORE_H
