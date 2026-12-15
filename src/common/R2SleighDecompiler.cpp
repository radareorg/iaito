#include "R2SleighDecompiler.h"
#include "Iaito.h"

R2SleighDecompiler::R2SleighDecompiler(QObject *parent)
    : R2JsonDecompiler(
          QStringLiteral("r2sleigh"),
          QStringLiteral("r2sleigh"),
          QStringLiteral("pd:sj"),
          QStringLiteral("r2sleigh"),
          AnnotationMode::Full,
          parent)
{}

bool R2SleighDecompiler::isAvailable()
{
    return Core()->cmdList("Lcc pd:s").contains(QStringLiteral("pd:s"));
}
