#ifndef R2AISETTINGSDIALOG_H
#define R2AISETTINGSDIALOG_H

#include <QDialog>
#include <QList>

class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QTabWidget;

class R2AiSettingsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit R2AiSettingsDialog(QWidget *parent);

private:
    struct FileEditor
    {
        QString path;
        QPlainTextEdit *editor;
    };

    void addFileTab(const QString &title, const char *path, const QString &description);
    void editApiKey();
    void save();
    bool readFile(const QString &path, QString &contents);
    bool saveFile(const QString &path, const QString &contents, bool privateFile = false);

    QTabWidget *tabs;
    QComboBox *provider;
    QLineEdit *model;
    QLineEdit *baseUrl;
    QList<FileEditor> fileEditors;
};

#endif // R2AISETTINGSDIALOG_H
