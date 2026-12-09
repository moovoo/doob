#ifndef TRIMSPLITDIALOG_H
#define TRIMSPLITDIALOG_H

#include <QDialog>
#include <QList>
#include <QString>

#include "tracklistdialog.h"

// The "Split / Trim" dialog: turns one source into N consecutive segments —
// a trim (one segment, the result of skipping/cutting) or a split (N >= 2
// segments, a partition of one chosen range: no overlaps, no gaps). Pure
// arithmetic over a duration; it needs no network and no player, so it is
// fully testable offscreen. The import wizard's review offers it from a
// row's context menu (the post-import row menus reuse it too): it takes
// the track's title, the source's total length and the current window as
// prefill, and answers with the segments' windows plus per-segment title
// suffixes (a trim keeps its title — an empty suffix). The split mode's
// "From tracklist…" button fills the table from a pasted tracklist
// (TracklistDialog): the parsed times become the boundaries, the parsed
// names the rows' titles.
class TrimSplitDialog : public QDialog
{
    Q_OBJECT
public:
    // One segment of the result: its window in source time (endMs == 0
    // runs to the end of the source) and the title suffix the caller
    // appends (" — k/N"; empty keeps the title).
    struct Segment
    {
        qint64 startMs = 0;
        qint64 endMs = 0;
        QString titleSuffix;
    };

    // title: the track's display name (the header). durationMs: the
    // source's total length in ms (0 = unknown — the end-based options
    // are disabled, only a start offset can be set). startMs/endMs: the
    // current window (the prefill; 0, 0 is the whole source).
    explicit TrimSplitDialog(const QString &title, qint64 durationMs,
                             qint64 startMs = 0, qint64 endMs = 0,
                             QWidget *parent = nullptr);

    // The segments as the fields currently read (validated on OK — the
    // caller uses the result only after an accept).
    QList<Segment> segments() const;

private:
    struct SplitRowData
    {
        qint64 startMs = 0;
        qint64 endMs = 0;
        QString suffix;       // the user's title text (empty until edited)
        bool suffixEdited = false;
    };

    void buildTrimPage();
    void buildSplitPage();
    // The segments as the fields currently read: the parse and the range
    // checks in one place (onOkClicked shows `*problem` when empty is
    // returned, segments() ignores it).
    QList<Segment> computeSegments(QString *problem) const;
    // The mode's result (empty, with `*problem` set, on a bad field).
    QList<Segment> trimResult(QString *problem) const;
    QList<Segment> splitResult(QString *problem) const;
    // The OK: validates the current mode's fields — accept, or show the
    // problem in the error label (the dialog stays open).
    void onOkClicked();
    void onModeChanged();
    void onTrimFieldsChanged();
    void onTrimLastToggled(bool checked);
    void onSplitCellChanged(int row, int column);
    void onAddSegmentClicked();
    void onRemoveSegmentClicked();
    void onSplitEvenlyClicked();
    // The "From tracklist…" button: the helper dialog's accepted entries
    // replace the table's rows (the times the boundaries, the names the
    // titles); a parse with nothing to partition shows an error.
    void onTracklistClicked();
    void applyTracklist(const QList<TracklistDialog::Entry> &entries);
    void updateSplitButtons();
    // The split table from m_rows (the k/N suffix for the unedited rows).
    void refreshSplitTable();
    // The selected split row (-1 when none or not exactly one).
    int selectedSplitRow() const;
    void showError(const QString &message);

    class QStackedWidget* m_stack = nullptr;
    class QToolButton* m_trimModeButton = nullptr;
    class QToolButton* m_splitModeButton = nullptr;
    // The trim mode.
    class QLineEdit* m_startEdit = nullptr;
    class QLineEdit* m_endEdit = nullptr;
    class QCheckBox* m_trimLastCheck = nullptr;
    class QLineEdit* m_trimLastEdit = nullptr;
    class QLabel* m_summaryLabel = nullptr;
    // The split mode.
    class QTableWidget* m_table = nullptr;
    class QPushButton* m_addButton = nullptr;
    class QPushButton* m_removeButton = nullptr;
    class QSpinBox* m_evenSpin = nullptr;
    class QPushButton* m_evenButton = nullptr;
    class QPushButton* m_tracklistButton = nullptr;
    class QLabel* m_errorLabel = nullptr;
    class UiState* m_state = nullptr;

    qint64 m_durationMs = 0;   // the source's total length (0 = unknown)
    qint64 m_rangeStart = 0;   // the current window (the split's range)
    qint64 m_rangeEnd = 0;     // ... end (0 = to the end of the source)
    QList<SplitRowData> m_rows;
    bool m_updating = false;   // programmatic table/field updates in flight
};

#endif // TRIMSPLITDIALOG_H
