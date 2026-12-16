#pragma once

#include "core/IaitoDescriptions.h"

namespace References {
RVA targetForToken(RVA offset, const QString &token, const QList<XrefDescription> &refs);
} // namespace References
