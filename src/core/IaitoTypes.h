#pragma once

#include <QString>
#if __has_include(<r_types_base.h>)
#include <r_types_base.h>
#else
#include <r_types.h>
#endif

// Global information for Iaito
#define APPNAME "Iaito"

/**
 * @brief Type to be used for all kinds of addresses/offsets in r2 address
 * space.
 */
typedef ut64 RVA;

/**
 * @brief Maximum value of RVA. Do NOT use this for specifying invalid values,
 * use RVA_INVALID instead.
 */
#define RVA_MAX UT64_MAX

/**
 * @brief Value for specifying an invalid RVA.
 */
#define RVA_INVALID RVA_MAX

inline QString RAddressString(RVA addr)
{
    return QStringLiteral("0x%1").arg(addr, 8, 16, QChar('0'));
}

inline QString RSizeString(RVA size)
{
    return QStringLiteral("0x%1").arg(size, 0, 16);
}

inline QString RHexString(RVA size)
{
    return QStringLiteral("0x%1").arg(size, 0, 16);
}

#ifdef IAITO_SOURCE_BUILD
#define IAITO_EXPORT Q_DECL_EXPORT
#else
#define IAITO_EXPORT Q_DECL_IMPORT
#endif

#if defined(__has_cpp_attribute)
#if __has_cpp_attribute(deprecated)
#define IAITO_DEPRECATED(msg) [[deprecated(msg)]]
#endif
#endif
#if !defined(IAITO_DEPRECATED)
#define IAITO_DEPRECATED(msg)
#endif
