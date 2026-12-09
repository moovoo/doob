#include "tracklistdialog.h"

#include "dialogplumbing.h"
#include "medialistmodel.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace {

// A time as "m:ss" or "h:mm:ss" (the same folding the split dialog's
// fields use — minutes and seconds may run past 60).
bool parseTimeToken(const QString &text, qint64 &ms)
{
    const QStringList parts =
        text.trimmed().split(QLatin1Char(':'), Qt::SkipEmptyParts);
    if (parts.size() < 2 || parts.size() > 3)
        return false;
    int totalSeconds = 0;
    for (const QString &part : parts) {
        bool ok = false;
        const int value = part.toInt(&ok);
        if (!ok || value < 0)
            return false;
        totalSeconds = (totalSeconds * 60) + value;
    }
    ms = static_cast<qint64>(totalSeconds) * 1000;
    return true;
}

// The auto mode's time shape: m:ss or h:mm:ss, not part of a longer
// number ("12:34" inside "112:345" is not a time).
const QRegularExpression &autoTimeRegex()
{
    static const QRegularExpression rx(
        QStringLiteral(R"((?<![\d:])(\d{1,3}:[0-5]?\d(?::[0-5]?\d)?)(?![\d:]))"));
    return rx;
}

// The entries in ascending time order, the same time once (the first
// occurrence wins — a stable sort keeps the text's order within a time).
void sortAndDedupe(QList<TracklistDialog::Entry> &entries)
{
    std::stable_sort(entries.begin(), entries.end(),
                     [](const TracklistDialog::Entry &a,
                        const TracklistDialog::Entry &b) {
                         return a.startMs < b.startMs;
                     });
    QList<TracklistDialog::Entry> out;
    for (const TracklistDialog::Entry &entry : entries) {
        if (!out.isEmpty() && out.last().startMs == entry.startMs)
            continue;
        out.append(entry);
    }
    entries = std::move(out);
}

// The separators a tracklist sprinkles around the time ("0:00 - Intro",
// "Intro — 2:34", "1:23:  Song"): stripped from both ends of the name.
QString cleanTitle(const QString &text)
{
    QString out = text;
    // The two ends: a leading or trailing run of separators (the regex's
    // alternatives anchor at ^ and $, so the name's inner spaces and
    // dashes stay; remove() strips every match).
    static const QRegularExpression edges(QStringLiteral(
        "^[\\s\\-–—:.\\t]+|[\\s\\-–—:.\\t]+$"));
    out.remove(edges);
    return out.trimmed();
}

} // namespace

TracklistDialog::TracklistDialog(QWidget *parent)
    : QDialog(parent)
{
    setObjectName("tracklistDialog");
    setWindowTitle("From tracklist…");
    resize(480, 400);

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(
        QStringLiteral("Paste the tracklist (a YouTube comment, a CD's "
                       "booklet text). Each line with a time becomes a "
                       "split boundary; the text after it names the track."),
        this));

    m_input = new QPlainTextEdit(this);
    m_input->setObjectName("tracklistInput");
    m_input->setPlaceholderText(
        QStringLiteral("0:00 Intro\n1:23 - Second track\nThird song  4:56"));
    layout->addWidget(m_input, 1);

    QHBoxLayout* modeRow = new QHBoxLayout;
    m_autoRadio = new QRadioButton(QStringLiteral("Auto"), this);
    m_autoRadio->setObjectName("autoModeRadio");
    m_autoRadio->setChecked(true);
    m_regexRadio = new QRadioButton(QStringLiteral("Custom regex:"), this);
    m_regexRadio->setObjectName("regexModeRadio");
    m_patternEdit = new QLineEdit(this);
    m_patternEdit->setObjectName("patternEdit");
    m_patternEdit->setEnabled(false);
    m_patternEdit->setPlaceholderText(
        QStringLiteral(R"((?<start>\d+:\d+)\s*-\s*(?<title>.+))"));
    modeRow->addWidget(m_autoRadio);
    modeRow->addWidget(m_regexRadio);
    modeRow->addWidget(m_patternEdit, 1);
    layout->addLayout(modeRow);

    m_patternHelp = new QLabel(this);
    m_patternHelp->setObjectName("patternHelp");
    m_patternHelp->setWordWrap(true);
    m_patternHelp->setText(
        QStringLiteral("Named groups: <b>(?&lt;start&gt;…)</b> the track's time "
                       "(m:ss or h:mm:ss), <b>(?&lt;title&gt;…)</b> optional. "
                       "One match per line. Example: "
                       "<code>(?&lt;start&gt;\\d+:\\d+)\\s*[-–]\\s*"
                       "(?&lt;title&gt;.+)</code>"));
    m_patternHelp->hide();
    layout->addWidget(m_patternHelp);

    m_previewLabel = new QLabel(this);
    m_previewLabel->setObjectName("previewLabel");
    m_previewLabel->setWordWrap(true);
    layout->addWidget(m_previewLabel);

    m_errorLabel = new QLabel(this);
    m_errorLabel->setObjectName("errorLabel");
    m_errorLabel->hide();
    layout->addWidget(m_errorLabel);

    QHBoxLayout* buttons = new QHBoxLayout;
    layout->addLayout(buttons);
    dialog::dialogButtons(this, buttons, "Cancel", "cancelButton", "OK",
                          "okButton", &TracklistDialog::onOkClicked);

    connect(m_input, &QPlainTextEdit::textChanged, this,
            &TracklistDialog::updatePreview);
    connect(m_patternEdit, &QLineEdit::textChanged, this,
            &TracklistDialog::updatePreview);
    connect(m_autoRadio, &QRadioButton::toggled, this, [this](bool checked) {
        m_patternEdit->setEnabled(!checked);
        m_patternHelp->setVisible(!checked);
        updatePreview();
    });

    m_state =
        dialog::dialogUiState(this, QStringLiteral("dialogs.tracklist"));
    updatePreview();
}

QList<TracklistDialog::Entry> TracklistDialog::parseAuto(const QString &text)
{
    QList<Entry> entries;
    const QRegularExpression &rx = autoTimeRegex();
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QRegularExpressionMatch match = rx.match(line);
        if (!match.hasMatch())
            continue; // no time on the line: not a track row
        qint64 ms = 0;
        if (!parseTimeToken(match.captured(1), ms))
            continue;
        // The name: the line without the time, its separator edges gone
        // ("0:00 - Intro" → "Intro", "Intro — 2:34" → "Intro").
        QString title = line;
        title.remove(match.captured(1));
        entries.append(Entry{ ms, cleanTitle(title) });
    }
    sortAndDedupe(entries);
    return entries;
}

QList<TracklistDialog::Entry> TracklistDialog::parseRegex(
    const QString &text, const QString &pattern, QString *problem)
{
    QList<Entry> entries;
    const QRegularExpression rx(pattern);
    if (!rx.isValid()) {
        if (problem != nullptr)
            *problem = QStringLiteral("The pattern is not a valid regular "
                                      "expression: %1")
                           .arg(rx.errorString());
        return entries;
    }
    if (!rx.namedCaptureGroups().contains(QStringLiteral("start"))) {
        if (problem != nullptr)
            *problem = QStringLiteral(
                "The pattern needs a named group (?<start>…) for the "
                "track's time.");
        return entries;
    }
    const bool hasTitle =
        rx.namedCaptureGroups().contains(QStringLiteral("title"));
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QRegularExpressionMatch match = rx.match(line);
        if (!match.hasMatch())
            continue; // no match on the line: skipped
        qint64 ms = 0;
        if (!parseTimeToken(match.captured(QStringLiteral("start")), ms))
            continue; // the group's text is not a time: skipped
        entries.append(Entry{ ms,
                              hasTitle
                                  ? match.captured(QStringLiteral("title"))
                                  : QString(), });
    }
    sortAndDedupe(entries);
    return entries;
}

QList<TracklistDialog::Entry> TracklistDialog::currentEntries(
    QString *problem) const
{
    if (problem != nullptr)
        problem->clear();
    if (m_input->toPlainText().trimmed().isEmpty()) {
        if (problem != nullptr)
            *problem = QStringLiteral("Paste a tracklist first.");
        return {};
    }
    if (m_regexRadio->isChecked())
        return parseRegex(m_input->toPlainText(), m_patternEdit->text(),
                          problem);
    return parseAuto(m_input->toPlainText());
}

void TracklistDialog::updatePreview()
{
    m_errorLabel->hide();
    QString problem;
    const QList<Entry> entries = currentEntries(&problem);
    if (!problem.isEmpty()) {
        m_previewLabel->setText(problem);
        return;
    }
    if (entries.isEmpty()) {
        m_previewLabel->setText(
            m_input->toPlainText().trimmed().isEmpty()
                ? QStringLiteral("No tracklist yet.")
                : QStringLiteral("No timestamps found in the text."));
        return;
    }
    QStringList shown;
    const qsizetype limit = qMin<qsizetype>(entries.size(), 4);
    for (int i = 0; i < limit; ++i) {
        const Entry &entry = entries.at(i);
        shown << QStringLiteral("%1%2")
                     .arg(MediaListModel::formatDuration(entry.startMs, true),
                          entry.title.isEmpty() ? QString()
                                                : QStringLiteral("  %1")
                                                      .arg(entry.title));
    }
    const QString plural = entries.size() == 1 ? QString() : QStringLiteral("s");
    const QString more = entries.size() > limit ? QStringLiteral(", …") : QString();
    m_previewLabel->setText(QStringLiteral("%1 track%2: %3%4")
                                .arg(entries.size())
                                .arg(plural)
                                .arg(shown.join(QStringLiteral(", ")))
                                .arg(more));
}

void TracklistDialog::onOkClicked()
{
    QString problem;
    const QList<Entry> entries = currentEntries(&problem);
    if (entries.isEmpty()) {
        showError(problem.isEmpty()
                      ? QStringLiteral("No timestamps found in the text.")
                      : problem);
        return;
    }
    m_entries = entries;
    accept();
}

void TracklistDialog::showError(const QString &message)
{
    m_errorLabel->setText(message);
    m_errorLabel->show();
}

#include "tracklistdialog.moc"
