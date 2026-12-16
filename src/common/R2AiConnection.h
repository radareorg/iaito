#ifndef R2AICONNECTION_H
#define R2AICONNECTION_H

#include <QCoreApplication>
#include <QList>
#include <QString>

class TempConfig;

struct R2AiConnection
{
    Q_DECLARE_TR_FUNCTIONS(R2AiConnection)

public:
    struct Agent
    {
        QString name;
        QString command;
        QString setup;
    };

    QString provider;
    QString model;
    QString baseUrl;
    QString agentCommand;

    static R2AiConnection current();
    static QList<Agent> agents();
    static QString agentUnavailableReason();
    static QString executable(const QString &command);
    bool isAgent() const { return provider == QLatin1String("acp"); }
    bool operator==(const R2AiConnection &) const = default;
    QString displayName() const;
    bool apply(TempConfig &config) const;
};

#endif // R2AICONNECTION_H
