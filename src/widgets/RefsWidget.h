#ifndef REFSWIDGET_H
#define REFSWIDGET_H

#include "widgets/ListDockWidget.h"

class ReferenceModel;

class RefsWidget : public ListDockWidget
{
    Q_OBJECT

public:
    explicit RefsWidget(MainWindow *main);

private slots:
    void refreshRefs();

private:
    RefreshDeferrer *refreshDeferrer;
    ReferenceModel *model;
};

#endif // REFSWIDGET_H
