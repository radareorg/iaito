#ifndef DECOMPILERCONTEXTMENU_H
#define DECOMPILERCONTEXTMENU_H

#include "common/TextEditDialog.h"
#include "core/Iaito.h"
#include <optional>
#include <QKeySequence>
#include <QMenu>

class MainWindow;

class DecompilerContextMenu : public QMenu
{
    Q_OBJECT

public:
    struct Token
    {
        RCodeMetaItemType type;
        QString name;
        RVA address = RVA_INVALID;
    };

    DecompilerContextMenu(QWidget *parent, MainWindow *mainWindow);
    ~DecompilerContextMenu();

    void addNavigationActions(QAction *followReference, QAction *find);
    QMenu *viewOptionsMenu() const;
    bool getIsTogglingBreakpoints();
    void setToken(std::optional<Token> token);
    RVA getFirstOffsetInLine();

signals:
    void copy();

public slots:
    void setOffset(RVA newOffset);
    void setDecompiledFunctionAddress(RVA functionAddr);
    void setFirstOffsetInLine(RVA firstOffset);
    void setAvailableBreakpoints(QVector<RVA> offsetList);

private slots:
    void aboutToShowSlot();
    void aboutToHideSlot();

    void actionCopyTriggered();
    void actionCopyInstructionAddressTriggered();
    void actionCopyReferenceAddressTriggered();
    void actionCopyDeepLinkTriggered();
    void actionEditAnnotationTriggered();

    void actionAddCommentTriggered();
    void actionDeleteCommentTriggered();

    void actionRenameThingHereTriggered();
    void actionDeleteNameTriggered();

    void actionEditFunctionVariablesTriggered();

    void actionXRefsTriggered();

    void actionToggleBreakpointTriggered();
    void actionAdvancedBreakpointTriggered();

    void actionContinueUntilTriggered();
    void actionSetPCTriggered();

private:
    RVA functionDetailsAddress() const;
    QString flagNameForToken() const;

    // Private variables
    MainWindow *mainWindow;
    RVA offset;
    RVA decompiledFunctionAddress;
    /**
     * Lowest offset among all offsets present in the line under cursor in the
     * decompiler widget.
     */
    RVA firstOffsetInLine;
    /**
     * When the actionToggleBreakpoint has been triggered, and it hasn't
     * finished executing, the value of this variable will be true, otherwise
     * false
     */
    bool isTogglingBreakpoints;
    /**
     * List of the offsets of all the breakpoints (enabled and disabled) that
     * are present in the line under cursor.
     */
    QVector<RVA> availableBreakpoints;
    std::optional<Token> token;

    // Actions and menus in the context menu
    QAction actionCopy;
    QAction actionCopyInstructionAddress;
    QAction actionCopyReferenceAddress;
    QAction actionCopyDeepLink;
    QAction actionEditAnnotation;
    QMenu *copyMenu;
    QMenu *editingMenu;
    QMenu *viewMenu;

    QAction actionShowInSubmenu;
    QAction actionShowReferenceInSubmenu;

    QAction actionAddComment;
    QAction actionDeleteComment;

    QAction actionRenameThingHere;
    QAction actionDeleteName;

    QAction actionEditFunctionVariables;
    QAction actionFunctionDetails;

    QAction actionXRefs;
    QAction actionShowAddress;
    QAction actionShowDisassembly;

    QAction actionToggleBreakpoint;
    QAction actionAdvancedBreakpoint;

    QMenu *breakpointsInLineMenu;

    QMenu *debugMenu;
    QAction actionContinueUntil;
    QAction actionSetPC;

    // Private Functions
    /**
     * @brief Sets the shortcut context in all the actions contained
     * in the specified QMenu to Qt::WidgetWithChildrenShortcut.
     *
     * @param menu - QMenu specified
     */
    void setShortcutContextInActions(QMenu *menu);
    void setupBreakpointsInLineMenu();
    void setIsTogglingBreakpoints(bool isToggling);

    // Set actions
    void setActionCopy();

    void setActionAddComment();
    void setActionDeleteComment();

    void setActionXRefs();
    void setActionShowAddress();
    void setActionShowDisassembly();

    void setActionRenameThingHere();
    void setActionDeleteName();

    void setActionEditFunctionVariables();

    void setActionToggleBreakpoint();
    void setActionAdvancedBreakpoint();

    void setActionContinueUntil();
    void setActionSetPC();

    // Add Menus
    void addDebugMenu();

    void updateShowInMenus();

    /**
     * @brief Check if the token is a reference (function name,
     * global variable, constant variable with an address).
     *
     * @return True if annotationHere is a reference, otherwise false.
     */
    bool isReference();
    /**
     * @brief Check if the token is a function variable
     * (local variable or function parameter).
     *
     * @return True if annotationHere is a function variable, otherwise false.
     */
    bool isFunctionVariable();
    /**
     * @brief Check if the function variable under the cursor is
     * present in radare2.
     *
     * @return True if the variable is present, otherwise false
     */
    bool variablePresentInR2();
};

#endif // DECOMPILERCONTEXTMENU_H
