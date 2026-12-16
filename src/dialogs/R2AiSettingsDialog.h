#ifndef R2AISETTINGSDIALOG_H
#define R2AISETTINGSDIALOG_H

#include <QDialog>
#include <QList>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;
class QSpinBox;
class QTabWidget;

class R2AiSettingsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit R2AiSettingsDialog(QWidget *parent, bool chooseAgent = false);

private:
    struct FileEditor
    {
        QString path;
        QPlainTextEdit *editor;
    };

    void addConnectionTab(bool chooseAgent);
    QWidget *createAgentPage();
    QWidget *createModelPage(QStringList providers);
    void updateAgentStatus();
    void addFileTab(const QString &title, const char *path, const QString &description);
    void editApiKey();
    void save();
    bool readFile(const QString &path, QString &contents);
    bool saveFile(const QString &path, const QString &contents, bool privateFile = false);

    QTabWidget *tabs;
    QRadioButton *agentMode;
    QComboBox *agent;
    QLineEdit *command;
    QSpinBox *timeout;
    QLabel *agentStatus;
    QPushButton *saveButton;
    QComboBox *provider;
    QLineEdit *model;
    QLineEdit *baseUrl;
    QList<FileEditor> fileEditors;
};

#endif // R2AISETTINGSDIALOG_H
