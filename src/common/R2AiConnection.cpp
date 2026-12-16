#include "R2AiConnection.h"
#include "TempConfig.h"
#include "core/Iaito.h"

#include <QFileInfo>
#include <QRegularExpression>

namespace R2AiResponse {

QString stripAnsi(QString text)
{
    static const QRegularExpression ansiPattern(QStringLiteral("\x1b\\[[0-?]*[ -/]*[@-~]"));
    text.remove(ansiPattern);
    return text;
}

QString normalizeNewlines(QString text)
{
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    return text;
}

QString cleanOutput(const QString &text)
{
    return normalizeNewlines(stripAnsi(text));
}

QJsonDocument parseJsonObjectResult(const QString &result)
{
    // Allow status text on either side of one object, but reject JSON arrays.
    QByteArray json = stripAnsi(result).toUtf8().trimmed();
    if (json.startsWith('[') && QJsonDocument::fromJson(json).isArray()) {
        return {};
    }
    const int begin = json.indexOf('{');
    const int end = json.lastIndexOf('}');
    if (begin >= 0 && end > begin) {
        json = json.mid(begin, end - begin + 1);
    }

    QJsonParseError error;
    QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return QJsonDocument();
    }
    return document;
}

int queuedTaskId(const QString &result)
{
    static const QRegularExpression queuedPattern(
        QStringLiteral("\\[async\\]\\s+task\\s+(\\d+)\\s+queued"));
    const QRegularExpressionMatch match = queuedPattern.match(stripAnsi(result));
    return match.hasMatch() ? match.captured(1).toInt() : 0;
}

bool isFinalState(const QString &state)
{
    return state == QLatin1String("complete") || state == QLatin1String("error")
           || state == QLatin1String("cancelled") || state == QLatin1String("stopped");
}

} // namespace R2AiResponse

QList<R2AiConnection::Agent> R2AiConnection::agents()
{
    return {
        {"pmai", "pmai --acp", tr("Install pmai, then run pmai to set up its default agent.")},
        {"OpenCode",
         "opencode acp",
         tr("npm install -g opencode-ai\nSign in with opencode auth login if needed.")},
        {"Codex",
         "codex-acp",
         tr("npm install -g @agentclientprotocol/codex-acp\nSign in with codex login.")},
        {"Claude",
         "claude-agent-acp",
         tr("Install Claude Code, then run\nnpm install -g @agentclientprotocol/claude-agent-acp"
            "\nRun claude to sign in.")}};
}

QString R2AiConnection::agentUnavailableReason()
{
#if defined(Q_OS_UNIX) && !defined(Q_OS_IOS) && !defined(Q_OS_ANDROID)
    if (Core()->getConfig("r2ai.acp.command").isNull()) {
        return tr("Update r2ai to use ACP agents. Run r2pm -Uci r2ai and restart iaito.");
    }
    if (r_sandbox_enable(false)) {
        return tr("ACP agents cannot run in the radare2 sandbox.");
    }
    return {};
#else
    return tr("ACP agents require a desktop Unix system such as macOS or Linux.");
#endif
}

R2AiConnection R2AiConnection::current()
{
    R2AiConnection connection;
    connection.provider = Core()->getConfig("r2ai.api");
    if (connection.isAgent()) {
        connection.agentCommand = Core()->getConfig("r2ai.acp.command");
    } else {
        connection.model = Core()->getConfig("r2ai.model");
        connection.baseUrl = Core()->getConfig("r2ai.baseurl");
    }
    return connection;
}

QString R2AiConnection::executable(const QString &command)
{
    // Use the same argument parser as the r2ai ACP launcher, including quoted paths.
    int count = 0;
    char **args = r_str_argv(command.toUtf8().constData(), &count);
    const QString program = args && count ? QString::fromUtf8(args[0]) : QString();
    r_str_argv_free(args);
    return program;
}

QString R2AiConnection::displayName() const
{
    if (isAgent()) {
        QString name = QFileInfo(executable(agentCommand)).fileName();
        for (const auto &agent : agents()) {
            if (agent.command == agentCommand) {
                name = agent.name;
                break;
            }
        }
        return QStringLiteral("ACP · %1").arg(name);
    }
    return model.isEmpty() ? provider : QStringLiteral("%1 · %2").arg(provider, model);
}

bool R2AiConnection::apply(TempConfig &config) const
{
    // Each tab keeps its original destination, even for follow-ups queued before a switch.
    if (*this == current()) {
        return true;
    }
    config.set("r2ai.api", provider);
    if (isAgent()) {
        config.set("r2ai.acp.command", agentCommand);
    } else {
        config.set("r2ai.model", model).set("r2ai.baseurl", baseUrl);
    }
    return *this == current();
}
