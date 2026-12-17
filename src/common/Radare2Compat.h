#ifndef IAITO_RADARE2_COMPAT_H
#define IAITO_RADARE2_COMPAT_H

#if defined(slots)
#pragma push_macro("slots")
#undef slots
#define IAITO_RESTORE_QT_SLOTS
#endif

#if defined(signals)
#pragma push_macro("signals")
#undef signals
#define IAITO_RESTORE_QT_SIGNALS
#endif

#if defined(emit)
#pragma push_macro("emit")
#undef emit
#define IAITO_RESTORE_QT_EMIT
#endif

#include <r_core.h>

// Keep Windows headers pulled in by r_core.h from shadowing std::min and std::max.
#ifdef _WIN32
#undef min
#undef max
#endif

#if R2_VERSION_NUMBER < 60000
#error "iaito requires radare2 6.0.0 or newer"
#endif

// The complete generic RBin resource API is available starting with ABI 117.
#if defined(R2_ABIVERSION) && R2_ABIVERSION >= 117
#define IAITO_HAS_R_BIN_RESOURCES 1
#else
#define IAITO_HAS_R_BIN_RESOURCES 0
#endif

inline RList *iaitoFilesystemDirectory(RFS *fs, const char *path)
{
#if R2_ABIVERSION >= 187
    return r_fs_dir(fs, path, UT64_MAX, R_FS_VIEW_NORMAL | R_FS_VIEW_SPECIAL);
#else
    return r_fs_dir(fs, path);
#endif
}

#ifdef IAITO_RESTORE_QT_EMIT
#pragma pop_macro("emit")
#undef IAITO_RESTORE_QT_EMIT
#endif

#ifdef IAITO_RESTORE_QT_SIGNALS
#pragma pop_macro("signals")
#undef IAITO_RESTORE_QT_SIGNALS
#endif

#ifdef IAITO_RESTORE_QT_SLOTS
#pragma pop_macro("slots")
#undef IAITO_RESTORE_QT_SLOTS
#endif

#endif // IAITO_RADARE2_COMPAT_H
