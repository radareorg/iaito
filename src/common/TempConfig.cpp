
#include "TempConfig.h"
#include "core/Iaito.h"

TempConfig::~TempConfig()
{
    for (auto i = resetValues.constBegin(); i != resetValues.constEnd(); ++i) {
        Core()->setConfig(i.key(), i.value());
    }
}

void TempConfig::rememberOriginal(const QString &key)
{
    if (!resetValues.contains(key)) {
        resetValues[key] = Core()->getConfig(key);
    }
}

TempConfig &TempConfig::set(const QString &key, const QString &value)
{
    rememberOriginal(key);
    Core()->setConfig(key, value);
    return *this;
}

TempConfig &TempConfig::set(const QString &key, const char *value)
{
    rememberOriginal(key);
    Core()->setConfig(key, value);
    return *this;
}

TempConfig &TempConfig::set(const QString &key, int value)
{
    rememberOriginal(key);
    Core()->setConfig(key, value);
    return *this;
}

TempConfig &TempConfig::set(const QString &key, bool value)
{
    rememberOriginal(key);
    Core()->setConfig(key, value);
    return *this;
}
