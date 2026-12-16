#include "References.h"

#include <QRegularExpression>

static QString normalizedActionToken(QString token)
{
    static const QRegularExpression punctuation(QStringLiteral(R"(^[^\w.:]+|[^\w.:]+$)"));
    token.replace(QChar::Nbsp, QLatin1Char(' '));
    return token.trimmed().toLower().remove(punctuation);
}

RVA References::targetForToken(RVA offset, const QString &token, const QList<XrefDescription> &refs)
{
    const QString key = normalizedActionToken(token);
    if (offset == RVA_INVALID || key.isEmpty()) {
        return RVA_INVALID;
    }

    RVA firstCall = RVA_INVALID;
    for (const XrefDescription &ref : refs) {
        if (ref.to == RVA_INVALID || ref.to == offset) {
            continue;
        }
        const QString name = normalizedActionToken(ref.to_str);
        if (key == RAddressString(ref.to) || key == QString::number(ref.to, 16)
            || key == name || name.startsWith(key + QLatin1Char(' '))) {
            return ref.to;
        }
        if (firstCall == RVA_INVALID && ref.type.contains("call", Qt::CaseInsensitive)) {
            firstCall = ref.to;
        }
    }
    return firstCall;
}
