#ifndef XREFSWIDGET_H
#define XREFSWIDGET_H

#include "widgets/ListDockWidget.h"

class ReferenceModel;

class XrefsWidget : public ListDockWidget
{
    Q_OBJECT

public:
    explicit XrefsWidget(MainWindow *main);

private slots:
    void refreshXrefs();

private:
    RefreshDeferrer *refreshDeferrer;
    ReferenceModel *model;
};

#endif // XREFSWIDGET_H
