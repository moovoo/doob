#ifndef TRACKLISTDIALOG_H
#define TRACKLISTDIALOG_H

#include <QDialog>
#include <QList>
#include <QString>

// The "From tracklist…" helper: a pasted tracklist (a YouTube comment,
// a CD's booklet text) turned into the split's boundaries, so the user
// does not type every time into the table by hand. Two modes:
//
// - **Auto** (the default): the usual shapes are recognised — a leading
//   or trailing "m:ss"/"h:mm:ss" per line, with optional dashes/colons/
//   dots/tabs around it ("0:00 Intro", "1:23 - Track", "Track  2:34").
//   Lines without a time are skipped; the entries come back in ascending
//   time order, duplicates (the same time twice) dropped.
// - **Custom regex**: the user's pattern with named groups — `(?<start>…)`
//   the track's time (parsed as m:ss or h:mm:ss) and an optional
//   `(?<title>…)`. One match per line.
//
// The dialog previews the parse live — and highlights it in the text
// field as it goes (the matched line as a faint band, the time token as
// a solid one), updating on every text, pattern or mode edit. TrimSplit
// Dialog maps the entries onto its split table (the names land in the
// Title column). Pure string work — no network, fully testable
// offscreen.
class TracklistDialog : public QDialog
{
    Q_OBJECT
public:
    // One parsed line: the track's start in source time and its name
    // (empty when the line carried none).
    struct Entry
    {
        qint64 startMs = 0;
        QString title;
    };

    // One parsed line's place in the pasted text (the highlight): the
    // line's index (0-based, '\n'-separated), the time token's range
    // within the line, and the whole line's length.
    struct Match
    {
        int line = 0;
        int timeStart = 0;
        int timeLength = 0;
        int length = 0;
    };

    explicit TracklistDialog(QWidget *parent = nullptr);

    // The parsed entries (ascending, duplicates dropped) — valid only
    // after an accept (OK parses; a failed parse keeps the dialog open).
    QList<Entry> entries() const { return m_entries; }

    // The parser, usable without the dialog (the tests drive it
    // directly): the auto heuristic, and the custom regex (with the
    // pattern's validity and the missing-`start`-group check reported
    // through `*problem`).
    // The parsers, with the optional match positions (the highlight);
    // the matches come back in the same order as the entries.
    static QList<Entry> parseAuto(const QString &text,
                                  QList<Match> *matches = nullptr);
    static QList<Entry> parseRegex(const QString &text,
                                   const QString &pattern,
                                   QString *problem,
                                   QList<Match> *matches = nullptr);

private slots:
    void onOkClicked();

private:
    // The live preview: the parse's shape (the count and the first few
    // entries) or the failure reason — plus the text field's highlights
    // (the matched lines, the time tokens), cleared on a failure.
    void updatePreview();
    void updateHighlights(const QString &problem, const QList<Match> &matches);
    // The entries as the fields currently read (the mode decides the
    // parser); empty on a failure, `*problem` the reason, the optional
    // `matches` the entries' positions.
    QList<Entry> currentEntries(QString *problem,
                                QList<Match> *matches = nullptr) const;
    void showError(const QString &message);

    class QPlainTextEdit* m_input = nullptr;
    class QRadioButton* m_autoRadio = nullptr;
    class QRadioButton* m_regexRadio = nullptr;
    class QLineEdit* m_patternEdit = nullptr;
    class QLabel* m_patternHelp = nullptr;
    class QLabel* m_previewLabel = nullptr;
    class QLabel* m_errorLabel = nullptr;
    class UiState* m_state = nullptr;
    QList<Entry> m_entries;
};

#endif // TRACKLISTDIALOG_H
