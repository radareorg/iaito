#ifndef IOMODESCONTROLLER_H
#define IOMODESCONTROLLER_H

#include "core/Iaito.h"

class IOModesController : public QObject

{
    Q_OBJECT
public:
    enum class Mode { READ_ONLY, CACHE, WRITE };
    bool prepareForWriting();
    bool canWrite();
    bool commitChanges(QWidget *parent = nullptr);
    bool allChangesComitted();
    Mode getIOMode();
    void setIOMode(Mode mode);

public slots:
    bool askCommitUnsavedChanges();
};

#endif // IOMODESCONTROLLER_H
