#ifndef DECOMPILERWIDGET_H
#define DECOMPILERWIDGET_H

#include <memory>
#include <QHash>
#include <QPointer>
#include <QSyntaxHighlighter>
#include <QTextEdit>
#include <QVector>

#include "Decompiler.h"
#include "MemoryDockWidget.h"
#include "common/AsyncTask.h"
#include "core/Iaito.h"

namespace Ui {
class DecompilerWidget;
}

class QTextEdit;
class QSyntaxHighlighter;
class QTextCursor;
class QContextMenuEvent;
class DecompilerContextMenu;
struct DecompiledCodeTextLine;

class DecompilerWidget : public MemoryDockWidget
{
    Q_OBJECT
protected:
    DecompilerContextMenu *mCtxMenu;

public:
    explicit DecompilerWidget(MainWindow *main);
    ~DecompilerWidget();
    static QString getWidgetType();
public slots:
    void highlightPC();
    void setAddressColumnVisible(bool visible);
    bool isAddressColumnVisible() const { return showAddressColumn; }
    void setDisassemblyColumnVisible(bool visible);
    bool isDisassemblyColumnVisible() const { return showDisassemblyColumn; }
private slots:
    /**
     * @brief Copy to clipboard what's needed depending on the state of text
     * widget.
     *
     * @note If something is selected in the text widget, copy selection.
     *       If something is highlighted, copy highlighted word.
     *       Otherwise, copy the line under cursor.
     */
    void copy();
    void fontsUpdatedSlot();
    void colorsUpdatedSlot();
    void refreshDecompiler();
    void decompilerSelected();
    void optionActivated(int index);
    void cursorPositionChanged();
    /**
     * @brief When the synced seek is changed, this refreshes the decompiler
     * widget if needed.
     *
     * Decompiler widget is not refreshed in the following two cases
     *     - Seek changed to an offset contained in the decompiled function.
     *     - Auto-refresh is disabled.
     */
    void seekChanged();
    void decompilationFinished(RCodeMeta *code);
    void startApprovedDecompilation();
    void editSourceFile();
    void openSourceDirectory();
    void editSourceLineMap();
    void selectSourcePath();

private slots:
    void cancelDecompilation();

private:
    struct SourceLocation
    {
        RVA address = RVA_INVALID;
        QString file;
        int line = 0;
        int column = 0;

        bool isValid() const { return address != RVA_INVALID && !file.isEmpty() && line > 0; }
    };

    std::unique_ptr<Ui::DecompilerWidget> ui;

    RefreshDeferrer *refreshDeferrer;

    QPointer<QSyntaxHighlighter> syntaxHighlighter;
    bool decompilerSelectionEnabled;
    bool showAddressColumn = false;
    bool showDisassemblyColumn = false;
    QHash<RVA, QString> disassemblyCache;
    QHash<QString, RVA> symbolTargets;
    QHash<RVA, QList<XrefDescription>> outgoingXRefsCache;
    QList<QTextEdit::ExtraSelection> findMatches;
    int currentFindMatch = -1;
    bool symbolTargetsReady = false;
    QTextCursor hoveredToken;
    QPoint tokenPressPosition;
    RVA pressedTokenTarget = RVA_INVALID;
    bool followedTokenOnClick = false;

    ut64 currentOffset = UT64_MAX;
    bool decompilationPending = false;

    bool seekFromCursor;
    int scrollerHorizontal;
    int scrollerVertical;
    RVA previousFunctionAddr;
    RVA decompiledFunctionAddr;
    RVA displayedFunctionAddr = RVA_INVALID;
    RVA approvedDecompilationFunctionAddr = RVA_INVALID;
    std::unique_ptr<RCodeMeta, void (*)(RCodeMeta *)> sourceCode;
    std::unique_ptr<RCodeMeta, void (*)(RCodeMeta *)> code;

    // Background decompilation task (if any)
    AsyncTask::Ptr currentDecompileTask;

    /**
     * Specifies the lowest offset of instructions among all the instructions in
     * the decompiled function.
     */
    RVA lowestOffsetInCode = RVA_MAX;
    /**
     * Specifies the highest offset of instructions among all the instructions
     * in the decompiled function.
     */
    RVA highestOffsetInCode = 0;

    /**
     * @brief Gets the current decompiler selected by the user.
     *
     * @return A pointer to the currently selected decompiler
     */
    Decompiler *getCurrentDecompiler();

    void refreshOptionsCombo();
    void refreshDisplayColumns();

    /**
     * @brief Calls the function doRefresh() if the address specified is a part
     * of the decompiled function.
     *
     * @param addr Address at which a change occurred.
     */
    void refreshIfChanged(RVA addr);
    /**
     * @brief Refreshes the decompiler.
     *
     * - This does the following if the specified offset is valid
     *     - Decompile function that contains the specified offset.
     *     - Clears all selections stored for highlighting purposes.
     *     - Reset previousFunctionAddr with the current function's address
     *       and decompiledFunctionAddr with the address of the function that
     *       was decompiled.
     * - If the offset is invalid, error message is shown in the text widget.
     *
     * @param addr Specified offset/offset in sync.
     */
    void doRefresh();
    /**
     * @brief Update fonts
     */
    void setupFonts();
    /**
     * @brief Update highlights in the text widget.
     *
     * These include respective highlights for:
     *     - Line under cursor
     *     - Word under cursor
     *     - Program Counter(PC) while debugging
     */
    void updateSelection();
    void setDecompilerSelections(QList<QTextEdit::ExtraSelection> selections);
    void showFindBar();
    void closeFindBar();
    void updateFindMatches(bool jump);
    void stepFindMatch(bool backward);
    void showFindMatch();
    void setHoveredToken(const QTextCursor &cursor);
    void updateDecompilerHover(const QPoint &pos, Qt::MouseButtons buttons);
    void refreshDecompilerHover();
    QTextCursor cursorOnCharacter(const QPoint &pos) const;
    RVA tokenTarget(QTextCursor &cursor);
    void invalidateTokenTargets();
    void cacheSymbolTarget(const QString &name, RVA address);
    RVA symbolTarget(const QString &name, RVA offset);
    /**
     * @brief Connect/Disconnect SIGNAL-SLOT connection that deals with changes
     * in cursor position.
     *
     * If the argument is true, then connect the SIGNAL-SLOT connection
     * that changes the view as cursor position gets changed in the text widget.
     * Otherwise, disconnect the corresponding signal with slot.
     *
     * @param connectPositionChange
     */
    void connectCursorPositionChanged(bool connectPositionChange);
    RVA updateCursorContext(const QTextCursor &cursor, bool resolveToken = true);
    void showDecompilerContextMenu(const QContextMenuEvent &event);
    /**
     * @brief Find the current global offset in sync and update cursor
     * to the position specified by this offset (found using positionForOffset()
     * )
     */
    void updateCursorPosition();

    QString getWindowTitle() const override;
    QWidget *widgetToFocusOnRaise() override;

    /**
     * @brief Event filter that intercept the following events:
     *     1. Double click
     *     2. Right click
     *
     * @param obj
     * @param event
     * @return
     */
    bool eventFilter(QObject *obj, QEvent *event) override;

    /**
     * @brief a wrapper around IaitoSeekable::seekToReference to seek to an
     * object which is referenced from the address under cursor
     */
    void seekToReference();

    /**
     * @brief Retrieve the Cursor for a location as close as possible to the
     * given address
     * @param addr - an address in the decompiled function
     * @return a Cursor object for the given address
     */
    QTextCursor getCursorForAddress(RVA addr);

    /**
     * @brief Append a highlighted line to the TextEdit
     * @param extraSelection - an ExtraSelection object colored with the
     * appropriate color
     * @return True on success, otherwise False
     */
    bool colorLine(QTextEdit::ExtraSelection extraSelection);

    /**
     * @brief This function is responsible for highlighting all the breakpoints
     * in the decompiler view. It will also run when a breakpoint is added,
     * removed or modified.
     */
    void highlightBreakpoints();
    /**
     * @brief Finds the earliest offset and breakpoints within the specified
     * range [startPos, endPos] in the specified RCodeMeta.
     *
     * This function is supposed to be used for finding the earliest offset and
     * breakpoints within the specified range [startPos, endPos]. This will set
     * the value of the variables 'RVA firstOffsetInLine' and 'QVector<RVA>
     * availableBreakpoints' in the context menu.
     *
     * @param startPos - Position of the start of the range(inclusive).
     * @param endPos - Position of the end of the range(exclusive).
     */
    void gatherBreakpointInfo(size_t startPos, size_t endPos);
    /**
     * @brief Finds the offset that's closest to the specified position in the
     * decompiled code.
     *
     * @note If no annotations that covers the specified position is found, the
     * first offset in the line containing specified position will be returned
     *
     * @param pos - Position of the decompiled code.
     * @return Offset for the specified position/first offset in line.
     */
    ut64 offsetForPosition(size_t pos);
    /**
     * @brief Returns the iaito:// deep link under the given viewport point, or
     * an empty string if the point is not over a link.
     */
    QString deepLinkAt(const QPoint &pos);
    /**
     * @brief Find the start position of the annotation with the offset that's
     * closest to the specified offset
     *
     * @param offset
     * @return Position found or SIZE_MAX
     */
    size_t positionForOffset(ut64 offset);
    /**
     * @brief Updates the view when breakpoints are changed
     */
    void updateBreakpoints(RVA addr);
    /**
     * @brief Set information about the breakpoints on the line in the context
     * menu
     */
    void setInfoForBreakpoints(const QTextCursor &cursor);
    /**
     * @brief Set the decompiler menu's token from the annotation or analysis
     * symbol at the cursor.
     */
    void setTokenAtCursor(const QTextCursor &cursor, RVA offset);
    /**
     * @brief Checks if the specified address is a part of the decompiled
     * function.
     *
     * @param addr An offset in the binary.
     * @return True if the specified is a part of the decompiled function, False
     * otherwise.
     */
    bool addressInRange(RVA addr);

    void setCode(RCodeMeta *code, RVA functionAddress = RVA_INVALID);
    void updateDisplayedCode(bool preserveFolds = true);

    void setHighlighter(bool codeMetaHighlighter);
    bool isSourceDecompilerSelected() const;
    void updateSourceControls();
    QVector<SourceLocation> sourceLocationsForCurrentFunction() const;
    SourceLocation sourceLocationForAddress(RVA addr) const;
    SourceLocation currentSourceLocation() const;
    QString resolveSourcePath(const QString &file) const;
    QString sourceMapText(const QVector<SourceLocation> &locations) const;
    bool applySourceMapText(const QString &text, const QVector<SourceLocation> &oldLocations);
};

#endif // DECOMPILERWIDGET_H
