#include "DecompilerContextMenu.h"
#include "ContextMenuIcons.h"
#include "MainWindow.h"
#include "common/DeepLink.h"
#include "common/ShortcutManager.h"
#include "dialogs/BreakpointsDialog.h"
#include "dialogs/CommentsDialog.h"
#include "dialogs/EditVariablesDialog.h"
#include "dialogs/FunctionDetailsDialog.h"
#include "dialogs/XrefsDialog.h"
#include "widgets/DecompilerWidget.h"

#include <QApplication>
#include <QClipboard>
#include <QInputDialog>
#include <QtCore>

DecompilerContextMenu::DecompilerContextMenu(QWidget *parent, MainWindow *mainWindow)
    : QMenu(parent)
    , mainWindow(mainWindow)
    , offset(RVA_INVALID)
    , decompiledFunctionAddress(RVA_INVALID)
    , firstOffsetInLine(RVA_INVALID)
    , isTogglingBreakpoints(false)
    , actionCopy(tr("Copy"), this)
    , actionCopyInstructionAddress(tr("Copy address (<address>)"), this)
    , actionCopyReferenceAddress(tr("Copy address of [flag] (<address>)"), this)
    , actionCopyDeepLink(tr("Copy deep link"), this)
    , actionEditAnnotation(tr("Edit annotation"), this)
    , actionShowInSubmenu(tr("Show in"), this)
    , actionAddComment(tr("Add Comment"), this)
    , actionDeleteComment(tr("Delete comment"), this)
    , actionRenameThingHere(tr("Rename function at cursor"), this)
    , actionDeleteName(tr("Delete <name>"), this)
    , actionEditFunctionVariables(tr("Edit variable <name of variable>"), this)
    , actionFunctionDetails(tr("Function details..."), this)
    , actionXRefs(tr("Show X-Refs"), this)
    , actionShowAddress(tr("Show addresses"), this)
    , actionShowDisassembly(tr("Show disassembly"), this)
    , actionToggleBreakpoint(tr("Add/remove breakpoint"), this)
    , actionAdvancedBreakpoint(tr("Advanced breakpoint"), this)
    , breakpointsInLineMenu(new QMenu(this))
    , actionContinueUntil(tr("Continue until line"), this)
    , actionSetPC(tr("Set PC"), this)
{
    setActionCopy(); // Sets all three copy actions
    addSeparator();

    setActionShowInSubmenu();
    copySeparator = addSeparator();

    setActionAddComment();
    setActionDeleteComment();

    setActionRenameThingHere();
    setActionDeleteName();

    setActionXRefs();
    setActionShowAddress();
    setActionShowDisassembly();

    setActionEditFunctionVariables();
    actionFunctionDetails.setObjectName(QStringLiteral("actionFunctionDetails"));
    addAction(&actionFunctionDetails);
    connect(&actionFunctionDetails, &QAction::triggered, this, [this] {
        const RVA address = functionDetailsAddress();
        if (address != RVA_INVALID && Core()->functionIn(address)) {
            FunctionDetailsDialog::showFunction(
                address, this->mainWindow ? this->mainWindow : parentWidget());
        }
    });

    addSeparator();
    addBreakpointMenu();
    addDebugMenu();
    addAction(&actionEditAnnotation);
    // actionEditAnnotation.setVisible(true);
    // actionEditAnnotation.setEnabled(true);

    using ContextMenuIcons::Icon;
    using ContextMenuIcons::setIcon;
    const QColor copyColor(56, 142, 60);
    const QColor navigationColor(103, 80, 164);
    const QColor annotationColor(67, 160, 71);
    const QColor analysisColor(0, 137, 190);
    const QColor viewColor(191, 128, 32);
    const QColor debugColor(216, 88, 64);

    setIcon(this, &actionCopy, Icon::Copy, copyColor);
    setIcon(this, &actionCopyInstructionAddress, Icon::Copy, copyColor);
    setIcon(this, &actionCopyReferenceAddress, Icon::Copy, copyColor);
    setIcon(this, &actionCopyDeepLink, Icon::Copy, copyColor);
    setIcon(this, &actionShowInSubmenu, Icon::Navigation, navigationColor);
    setIcon(this, &actionAddComment, Icon::Comment, annotationColor);
    setIcon(this, &actionDeleteComment, Icon::Delete, debugColor);
    setIcon(this, &actionRenameThingHere, Icon::Rename, annotationColor);
    setIcon(this, &actionDeleteName, Icon::Delete, debugColor);
    setIcon(this, &actionEditFunctionVariables, Icon::Edit, analysisColor);
    setIcon(this, &actionFunctionDetails, Icon::Edit, analysisColor);
    setIcon(this, &actionXRefs, Icon::XRefs, analysisColor);
    setIcon(this, &actionShowAddress, Icon::View, viewColor);
    setIcon(this, &actionShowDisassembly, Icon::View, viewColor);
    setIcon(this, breakpointMenu->menuAction(), Icon::Breakpoint, debugColor);
    setIcon(this, &actionToggleBreakpoint, Icon::Breakpoint, debugColor);
    setIcon(this, &actionAdvancedBreakpoint, Icon::Edit, debugColor);
    setIcon(this, debugMenu->menuAction(), Icon::Debug, debugColor);
    setIcon(this, &actionContinueUntil, Icon::Navigation, debugColor);
    setIcon(this, &actionSetPC, Icon::Debug, debugColor);
    setIcon(this, &actionEditAnnotation, Icon::Edit, annotationColor);

    setShortcutContextInActions(this);

    connect(
        &actionEditAnnotation,
        &QAction::triggered,
        this,
        &DecompilerContextMenu::actionEditAnnotationTriggered);
    connect(this, &DecompilerContextMenu::aboutToShow, this, &DecompilerContextMenu::aboutToShowSlot);
    connect(this, &DecompilerContextMenu::aboutToHide, this, &DecompilerContextMenu::aboutToHideSlot);
}

DecompilerContextMenu::~DecompilerContextMenu() {}

void DecompilerContextMenu::setToken(std::optional<Token> token)
{
    this->token = std::move(token);
}

void DecompilerContextMenu::setOffset(RVA newOffset)
{
    offset = newOffset;
}

void DecompilerContextMenu::setDecompiledFunctionAddress(RVA functionAddr)
{
    decompiledFunctionAddress = functionAddr;
}

void DecompilerContextMenu::setFirstOffsetInLine(RVA firstOffset)
{
    firstOffsetInLine = firstOffset;
    actionAddComment.setEnabled(firstOffset != RVA_INVALID);
    actionDeleteComment.setEnabled(firstOffset != RVA_INVALID);
}

RVA DecompilerContextMenu::getFirstOffsetInLine()
{
    return firstOffsetInLine;
}

void DecompilerContextMenu::setAvailableBreakpoints(QVector<RVA> offsetList)
{
    availableBreakpoints = offsetList;
}

void DecompilerContextMenu::setupBreakpointsInLineMenu()
{
    breakpointsInLineMenu->clear();
    for (auto curOffset : this->availableBreakpoints) {
        QAction *action = breakpointsInLineMenu->addAction(RAddressString(curOffset));
        action->setIcon(actionToggleBreakpoint.icon());
        action->setIconVisibleInMenu(true);
        connect(action, &QAction::triggered, this, [this, curOffset] {
            BreakpointsDialog::editBreakpoint(Core()->getBreakpointAt(curOffset), this);
        });
    }
}

void DecompilerContextMenu::setShortcutContextInActions(QMenu *menu)
{
    for (QAction *action : menu->actions()) {
        if (action->isSeparator()) {
            // Do nothing
        } else if (action->menu()) {
            setShortcutContextInActions(action->menu());
        } else {
            action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        }
    }
}

void DecompilerContextMenu::setIsTogglingBreakpoints(bool isToggling)
{
    isTogglingBreakpoints = isToggling;
}

bool DecompilerContextMenu::getIsTogglingBreakpoints()
{
    return isTogglingBreakpoints;
}

void DecompilerContextMenu::aboutToHideSlot()
{
    actionAddComment.setVisible(true);
    actionRenameThingHere.setVisible(true);
    actionRenameThingHere.setEnabled(true);
    // actionEditAnnotation.setVisible(true);
    // actionEditAnnotation.setEnabled(true);
    actionDeleteName.setVisible(false);
    actionEditFunctionVariables.setVisible(true);
    actionEditFunctionVariables.setEnabled(true);
    actionXRefs.setVisible(true);
    setToolTipsVisible(false);
}

void DecompilerContextMenu::aboutToShowSlot()
{
    const RVA detailsAddress = functionDetailsAddress();
    actionFunctionDetails.setEnabled(
        detailsAddress != RVA_INVALID && Core()->functionIn(detailsAddress));
    DecompilerWidget *decompilerWidget = qobject_cast<DecompilerWidget *>(parentWidget());
    actionShowAddress.setChecked(decompilerWidget && decompilerWidget->isAddressColumnVisible());
    actionShowDisassembly.setChecked(
        decompilerWidget && decompilerWidget->isDisassemblyColumnVisible());

    actionAddComment.setVisible(true);
    actionAddComment.setEnabled(firstOffsetInLine != RVA_INVALID);
    if (this->firstOffsetInLine != RVA_MAX) {
        actionShowInSubmenu.setVisible(true);
        QString comment = Core()->getCommentAt(firstOffsetInLine);
        if (comment.isEmpty()) {
            actionDeleteComment.setVisible(false);
            actionAddComment.setText(tr("Add Comment"));
        } else {
            actionDeleteComment.setVisible(true);
            actionAddComment.setText(tr("Edit Comment"));
        }
    } else {
        actionShowInSubmenu.setVisible(false);
        actionAddComment.setText(tr("Add Comment"));
        actionDeleteComment.setVisible(false);
    }

    setupBreakpointsInLineMenu();

    // Only show debug options if we are currently debugging
    debugMenu->menuAction()->setVisible(Core()->currentlyDebugging);

    bool hasBreakpoint = !this->availableBreakpoints.isEmpty();
    int numberOfBreakpoints = this->availableBreakpoints.size();
    if (numberOfBreakpoints == 0) {
        actionToggleBreakpoint.setText(tr("Add breakpoint"));
    } else if (numberOfBreakpoints == 1) {
        actionToggleBreakpoint.setText(tr("Remove breakpoint"));
    } else {
        actionToggleBreakpoint.setText(tr("Remove all breakpoints in line"));
    }
    if (numberOfBreakpoints > 1) {
        actionAdvancedBreakpoint.setMenu(breakpointsInLineMenu);
    } else {
        actionAdvancedBreakpoint.setMenu(nullptr);
    }
    actionAdvancedBreakpoint.setText(
        hasBreakpoint ? tr("Edit breakpoint") : tr("Advanced breakpoint"));

    QString progCounterName = Core()->getRegisterName("PC").toUpper();
    actionSetPC.setText(tr("Set %1 here").arg(progCounterName));

    const bool canRename = token && token->type != R_CODEMETA_TYPE_CONSTANT_VARIABLE;
    actionRenameThingHere.setVisible(canRename);
    actionRenameThingHere.setEnabled(canRename);
    actionDeleteName.setVisible(false);
    copySeparator->setVisible(isReference());
    if (canRename) {
        if (token->type == R_CODEMETA_TYPE_FUNCTION_NAME) {
            actionRenameThingHere.setText(tr("Rename function %1").arg(token->name));
        } else if (token->type == R_CODEMETA_TYPE_GLOBAL_VARIABLE) {
            const QString name = flagNameForToken();
            if (name.isEmpty()) {
                actionRenameThingHere.setText(tr("Add name to %1").arg(token->name));
            } else {
                actionRenameThingHere.setText(tr("Rename %1").arg(name));
                actionDeleteName.setText(tr("Remove %1").arg(name));
                actionDeleteName.setVisible(true);
            }
        }
    }
    actionCopyInstructionAddress.setVisible(offset != RVA_INVALID);
    actionCopyInstructionAddress.setText(tr("Copy address (%1)").arg(RAddressString(offset)));
    actionXRefs.setVisible(isReference());
    if (isReference()) {
        actionCopyReferenceAddress.setVisible(true);
        RVA referenceAddr = token->address;
        const QString flagName = flagNameForToken();
        if (token->type == R_CODEMETA_TYPE_FUNCTION_NAME) {
            actionCopyReferenceAddress.setText(
                tr("Copy address of %1 (%2)").arg(token->name, RAddressString(referenceAddr)));
        } else if (!flagName.isEmpty()) {
            actionCopyReferenceAddress.setText(
                tr("Copy address of %1 (%2)").arg(flagName, RAddressString(referenceAddr)));
        } else {
            actionCopyReferenceAddress.setText(
                tr("Copy address (%1)").arg(RAddressString(referenceAddr)));
        }
    } else {
        actionCopyReferenceAddress.setVisible(false);
    }
    if (actionShowInSubmenu.menu() != nullptr) {
        actionShowInSubmenu.menu()->deleteLater();
    }
    actionShowInSubmenu.setMenu(mainWindow ? mainWindow->createShowInMenu(this, offset) : nullptr);
    updateTargetMenuActions();

    actionEditFunctionVariables.setVisible(isFunctionVariable());
    if (isFunctionVariable()) {
        actionEditFunctionVariables.setText(tr("Edit variable %1").arg(token->name));
        actionRenameThingHere.setText(tr("Rename variable %1").arg(token->name));
        const bool present = variablePresentInR2();
        actionEditFunctionVariables.setEnabled(present);
        actionRenameThingHere.setEnabled(present);
        setToolTipsVisible(!present);
    }
}

// Set up actions

void DecompilerContextMenu::setActionCopy() // Set all three copy actions
{
    connect(&actionCopy, &QAction::triggered, this, &DecompilerContextMenu::actionCopyTriggered);
    addAction(&actionCopy);
    ShortcutMgr()->bindAction("decompiler.copy", &actionCopy);

    connect(
        &actionCopyInstructionAddress,
        &QAction::triggered,
        this,
        &DecompilerContextMenu::actionCopyInstructionAddressTriggered);
    addAction(&actionCopyInstructionAddress);

    connect(
        &actionCopyReferenceAddress,
        &QAction::triggered,
        this,
        &DecompilerContextMenu::actionCopyReferenceAddressTriggered);
    addAction(&actionCopyReferenceAddress);
    ShortcutMgr()->bindAction("decompiler.copyAddress", &actionCopyReferenceAddress);

    connect(
        &actionCopyDeepLink,
        &QAction::triggered,
        this,
        &DecompilerContextMenu::actionCopyDeepLinkTriggered);
    addAction(&actionCopyDeepLink);
}

void DecompilerContextMenu::setActionShowInSubmenu()
{
    addAction(&actionShowInSubmenu);
}

void DecompilerContextMenu::setActionAddComment()
{
    actionAddComment.setObjectName(QStringLiteral("actionAddComment"));
    actionAddComment.setEnabled(firstOffsetInLine != RVA_INVALID);
    connect(
        &actionAddComment,
        &QAction::triggered,
        this,
        &DecompilerContextMenu::actionAddCommentTriggered);
    addAction(&actionAddComment);
    ShortcutMgr()->bindAction("decompiler.comment", &actionAddComment);
}

void DecompilerContextMenu::setActionDeleteComment()
{
    actionDeleteComment.setObjectName(QStringLiteral("actionDeleteComment"));
    connect(
        &actionDeleteComment,
        &QAction::triggered,
        this,
        &DecompilerContextMenu::actionDeleteCommentTriggered);
    addAction(&actionDeleteComment);
}

void DecompilerContextMenu::setActionXRefs()
{
    connect(&actionXRefs, &QAction::triggered, this, &DecompilerContextMenu::actionXRefsTriggered);
    addAction(&actionXRefs);
    ShortcutMgr()->bindAction("decompiler.xrefs", &actionXRefs);
}

void DecompilerContextMenu::setActionShowAddress()
{
    actionShowAddress.setObjectName(QStringLiteral("actionShowAddresses"));
    actionShowAddress.setCheckable(true);
    actionShowAddress.setToolTip(tr("Show the address associated with each decompiled line."));
    connect(&actionShowAddress, &QAction::triggered, this, [this](bool checked) {
        DecompilerWidget *decompilerWidget = qobject_cast<DecompilerWidget *>(parentWidget());
        if (decompilerWidget) {
            decompilerWidget->setAddressColumnVisible(checked);
        }
    });
    addAction(&actionShowAddress);
}

void DecompilerContextMenu::setActionShowDisassembly()
{
    actionShowDisassembly.setObjectName(QStringLiteral("actionShowDisassembly"));
    actionShowDisassembly.setCheckable(true);
    actionShowDisassembly.setToolTip(tr("Show disassembly beside the decompiled code, like pdca."));
    connect(&actionShowDisassembly, &QAction::triggered, this, [this](bool checked) {
        DecompilerWidget *decompilerWidget = qobject_cast<DecompilerWidget *>(parentWidget());
        if (decompilerWidget) {
            decompilerWidget->setDisassemblyColumnVisible(checked);
        }
    });
    addAction(&actionShowDisassembly);
}

void DecompilerContextMenu::setActionRenameThingHere()
{
    actionRenameThingHere.setObjectName(QStringLiteral("actionRenameThingHere"));
    ShortcutMgr()->bindAction("decompiler.rename", &actionRenameThingHere);
    connect(
        &actionRenameThingHere,
        &QAction::triggered,
        this,
        &DecompilerContextMenu::actionRenameThingHereTriggered);
    addAction(&actionRenameThingHere);
    actionRenameThingHere.setToolTip(
        tr("Can't rename this variable.<br>"
           "Only local variables defined in disassembly can be renamed."));
}

void DecompilerContextMenu::setActionDeleteName()
{
    connect(
        &actionDeleteName,
        &QAction::triggered,
        this,
        &DecompilerContextMenu::actionDeleteNameTriggered);
    addAction(&actionDeleteName);
    actionDeleteName.setVisible(false);
}

void DecompilerContextMenu::setActionEditFunctionVariables()
{
    connect(
        &actionEditFunctionVariables,
        &QAction::triggered,
        this,
        &DecompilerContextMenu::actionEditFunctionVariablesTriggered);
    addAction(&actionEditFunctionVariables);
    ShortcutMgr()->bindAction("decompiler.editVariables", &actionEditFunctionVariables);
    actionEditFunctionVariables.setToolTip(
        tr("Can't edit this variable.<br>"
           "Only local variables defined in disassembly can be edited."));
}

void DecompilerContextMenu::setActionToggleBreakpoint()
{
    connect(
        &actionToggleBreakpoint,
        &QAction::triggered,
        this,
        &DecompilerContextMenu::actionToggleBreakpointTriggered);
    ShortcutMgr()->bindAction("decompiler.toggleBreakpoint", &actionToggleBreakpoint);
}

void DecompilerContextMenu::setActionAdvancedBreakpoint()
{
    connect(
        &actionAdvancedBreakpoint,
        &QAction::triggered,
        this,
        &DecompilerContextMenu::actionAdvancedBreakpointTriggered);
    ShortcutMgr()->bindAction("decompiler.advancedBreakpoint", &actionAdvancedBreakpoint);
}

void DecompilerContextMenu::setActionContinueUntil()
{
    connect(
        &actionContinueUntil,
        &QAction::triggered,
        this,
        &DecompilerContextMenu::actionContinueUntilTriggered);
}

void DecompilerContextMenu::setActionSetPC()
{
    connect(&actionSetPC, &QAction::triggered, this, &DecompilerContextMenu::actionSetPCTriggered);
}

// Set up action responses

void DecompilerContextMenu::actionCopyTriggered()
{
    emit copy();
}

void DecompilerContextMenu::actionCopyInstructionAddressTriggered()
{
    QClipboard *clipboard = QApplication::clipboard();
    clipboard->setText(RAddressString(offset));
}

void DecompilerContextMenu::actionEditAnnotationTriggered()
{
    const RVA functionAddress = decompiledFunctionAddress;
    if (functionAddress == RVA_INVALID) {
        return;
    }
    TextEditDialog dialog(Core()->cmdRawAt("anos", functionAddress), this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QString text = dialog.getEditedText();
    const QString command
        = text.isEmpty()
              ? QStringLiteral("ano-")
              : QStringLiteral("ano=base64:%1").arg(QString::fromLatin1(text.toUtf8().toBase64()));
    Core()->cmdRawAt(command, functionAddress);
    this->mainWindow->refreshAll();
}

void DecompilerContextMenu::actionCopyReferenceAddressTriggered()
{
    if (isReference()) {
        QApplication::clipboard()->setText(RAddressString(token->address));
    }
}

void DecompilerContextMenu::actionCopyDeepLinkTriggered()
{
    DeepLink::copyForOffset(this, offset, QStringLiteral("decompiler"));
}

void DecompilerContextMenu::actionAddCommentTriggered()
{
    if (firstOffsetInLine == RVA_INVALID) {
        return;
    }
    CommentsDialog::addOrEditComment(this->firstOffsetInLine, parentWidget());
    if (auto *widget = qobject_cast<DecompilerWidget *>(parentWidget())) {
        widget->setFocus(Qt::OtherFocusReason);
    }
}

void DecompilerContextMenu::actionDeleteCommentTriggered()
{
    if (firstOffsetInLine == RVA_INVALID) {
        return;
    }
    Core()->delComment(this->firstOffsetInLine);
}

void DecompilerContextMenu::actionRenameThingHereTriggered()
{
    if (!token || token->type == R_CODEMETA_TYPE_CONSTANT_VARIABLE) {
        return;
    }
    const Token target = *token;
    const RVA functionAddress = decompiledFunctionAddress;
    bool ok;
    if (target.type == R_CODEMETA_TYPE_FUNCTION_NAME) {
        const bool defined = Core()->functionAt(target.address) != nullptr;
        const QString title
            = defined ? tr("Rename function %1").arg(target.name)
                      : tr("Define this function at %1").arg(RAddressString(target.address));
        const QString name
            = QInputDialog::getText(
                  parentWidget(), title, tr("Function name:"), QLineEdit::Normal, target.name, &ok)
                  .trimmed();
        if (ok && !name.isEmpty()) {
            if (defined) {
                Core()->renameFunction(target.address, name);
            } else {
                Core()->createFunctionAt(target.address, name);
            }
        }
    } else if (target.type == R_CODEMETA_TYPE_GLOBAL_VARIABLE) {
        const QString oldName = flagNameForToken();
        const QString title = oldName.isEmpty() ? tr("Add name to %1").arg(target.name)
                                                : tr("Rename %1").arg(oldName);
        const QString name = QInputDialog::getText(
                                 parentWidget(),
                                 title,
                                 tr("Enter name"),
                                 QLineEdit::Normal,
                                 oldName.isEmpty() ? target.name : oldName,
                                 &ok)
                                 .trimmed();
        if (ok && !name.isEmpty()) {
            if (oldName.isEmpty()) {
                Core()->addFlag(target.address, name, 1);
            } else {
                Core()->renameFlag(oldName, name);
            }
        }
    } else if (isFunctionVariable()) {
        if (!variablePresentInR2()) {
            QMessageBox::critical(
                parentWidget(),
                tr("Rename local variable %1").arg(target.name),
                tr("Only variables recorded in the function analysis can be renamed."));
            return;
        }
        const QString name = QInputDialog::getText(
                                 parentWidget(),
                                 tr("Rename %1").arg(target.name),
                                 tr("Enter name"),
                                 QLineEdit::Normal,
                                 target.name,
                                 &ok)
                                 .trimmed();
        if (ok && !name.isEmpty()) {
            Core()->renameFunctionVariable(name, target.name, functionAddress);
        }
    }
}

void DecompilerContextMenu::actionDeleteNameTriggered()
{
    if (token && token->type == R_CODEMETA_TYPE_GLOBAL_VARIABLE) {
        const QString name = flagNameForToken();
        if (!name.isEmpty()) {
            Core()->delFlag(name);
        }
    }
}

void DecompilerContextMenu::actionEditFunctionVariablesTriggered()
{
    if (!isFunctionVariable()) {
        return;
    } else if (!variablePresentInR2()) {
        QMessageBox::critical(
            this,
            tr("Edit local variable %1").arg(token->name),
            tr("Can't edit this variable. Only local variables defined in "
               "disassembly can be edited."));
        return;
    }
    EditVariablesDialog dialog(decompiledFunctionAddress, token->name, this);
    dialog.exec();
}

void DecompilerContextMenu::actionXRefsTriggered()
{
    if (!isReference()) {
        return;
    }
    XrefsDialog dialog(mainWindow, nullptr);
    QString displayString = (token->type == R_CODEMETA_TYPE_FUNCTION_NAME)
                                ? token->name
                                : RAddressString(token->address);
    dialog.fillRefsForAddress(token->address, displayString, false);
    dialog.exec();
}

void DecompilerContextMenu::actionToggleBreakpointTriggered()
{
    if (!this->availableBreakpoints.isEmpty()) {
        setIsTogglingBreakpoints(true);
        for (auto offsetToRemove : this->availableBreakpoints) {
            Core()->toggleBreakpoint(offsetToRemove);
        }
        this->availableBreakpoints.clear();
        setIsTogglingBreakpoints(false);
        return;
    }
    if (this->firstOffsetInLine == RVA_MAX)
        return;

    Core()->toggleBreakpoint(this->firstOffsetInLine);
}

void DecompilerContextMenu::actionAdvancedBreakpointTriggered()
{
    if (!availableBreakpoints.empty()) {
        // Edit the earliest breakpoint in the line
        BreakpointsDialog::editBreakpoint(
            Core()->getBreakpointAt(this->availableBreakpoints.first()), this);
    } else {
        // Add a breakpoint to the earliest offset in the line
        BreakpointsDialog::createNewBreakpoint(this->firstOffsetInLine, this);
    }
}

void DecompilerContextMenu::actionContinueUntilTriggered()
{
    Core()->continueUntilDebug(RAddressString(offset));
}

void DecompilerContextMenu::actionSetPCTriggered()
{
    QString progCounterName = Core()->getRegisterName("PC");
    Core()->setRegister(progCounterName, RAddressString(offset).toUpper());
}

// Set up menus

void DecompilerContextMenu::addBreakpointMenu()
{
    breakpointMenu = addMenu(tr("Breakpoint"));

    setActionToggleBreakpoint();
    breakpointMenu->addAction(&actionToggleBreakpoint);
    setActionAdvancedBreakpoint();
    breakpointMenu->addAction(&actionAdvancedBreakpoint);
}

void DecompilerContextMenu::addDebugMenu()
{
    debugMenu = addMenu(tr("Debug"));

    setActionContinueUntil();
    debugMenu->addAction(&actionContinueUntil);
    setActionSetPC();
    debugMenu->addAction(&actionSetPC);
}

void DecompilerContextMenu::updateTargetMenuActions()
{
    for (auto action : showTargetMenuActions) {
        removeAction(action);
        auto menu = action->menu();
        if (menu) {
            menu->deleteLater();
        }
        action->deleteLater();
    }
    showTargetMenuActions.clear();
    if (mainWindow && isReference()) {
        QString name;
        QMenu *menu = NULL;
        if (token->type == R_CODEMETA_TYPE_GLOBAL_VARIABLE
            || token->type == R_CODEMETA_TYPE_CONSTANT_VARIABLE) {
            menu = mainWindow
                       ->createShowInMenu(this, token->address, MainWindow::AddressTypeHint::Data);
            const QString flagName = flagNameForToken();
            if (!flagName.isEmpty()) {
                name = tr("Show %1 in").arg(flagName);
            } else {
                name = tr("Show %1 in").arg(RAddressString(token->address));
            }
        } else if (token->type == R_CODEMETA_TYPE_FUNCTION_NAME) {
            menu = mainWindow->createShowInMenu(
                this, token->address, MainWindow::AddressTypeHint::Function);
            name = tr("%1 (%2)").arg(token->name, RAddressString(token->address));
        }
        auto action = new QAction(name, this);
        action->setIcon(actionShowInSubmenu.icon());
        action->setIconVisibleInMenu(true);
        showTargetMenuActions.append(action);
        action->setMenu(menu);
        insertActions(copySeparator, showTargetMenuActions);
    }
}

RVA DecompilerContextMenu::functionDetailsAddress() const
{
    return token && token->type == R_CODEMETA_TYPE_FUNCTION_NAME ? token->address
                                                                 : decompiledFunctionAddress;
}

bool DecompilerContextMenu::isReference()
{
    return token && token->address != RVA_INVALID
           && (token->type == R_CODEMETA_TYPE_FUNCTION_NAME
               || token->type == R_CODEMETA_TYPE_GLOBAL_VARIABLE
               || token->type == R_CODEMETA_TYPE_CONSTANT_VARIABLE);
}

bool DecompilerContextMenu::isFunctionVariable()
{
    return token
           && (token->type == R_CODEMETA_TYPE_LOCAL_VARIABLE
               || token->type == R_CODEMETA_TYPE_FUNCTION_PARAMETER);
}

bool DecompilerContextMenu::variablePresentInR2()
{
    auto core = Core()->core();
    RAnalFunction *function = r_anal_get_function_at(core->anal, decompiledFunctionAddress);
    return function && r_anal_function_get_var_byname(function, token->name.toUtf8().constData());
}

QString DecompilerContextMenu::flagNameForToken() const
{
    auto core = Core()->core();
    RFlagItem *flag = r_flag_get(core->flags, token->name.toUtf8().constData());
    if (!flag || flag->addr != token->address) {
        flag = r_flag_get_i(core->flags, token->address);
    }
    return flag ? QString::fromUtf8(flag->name) : QString();
}
