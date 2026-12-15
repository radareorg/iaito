#ifndef R2SLEIGH_DECOMPILER_H
#define R2SLEIGH_DECOMPILER_H

#include "Decompiler.h"

class R2SleighDecompiler : public R2JsonDecompiler
{
    Q_OBJECT

public:
    explicit R2SleighDecompiler(QObject *parent = nullptr);

    QString getConfigPrefix() const override { return QStringLiteral("r2s"); }

    static bool isAvailable();
};

#endif // R2SLEIGH_DECOMPILER_H
