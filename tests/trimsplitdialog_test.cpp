#include <QtTest>

#include "settingsmanager.h"
#include "trimsplitdialog.h"
#include "tracklistdialog.h"

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QToolButton>

#include <memory>

namespace {
// The "Split / Trim" dialog: pure window arithmetic over a duration. The
// tests drive the fields through their objectNames (a programmatic click
// on OK runs the same validation a mouse click would).
class TrimSplitDialogTest : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();

    // The trim mode.
    void trimKeepsTitleAndUsesPrefillWindow();
    void trimStartAndEnd();
    void trimLastComputesTheEnd();
    void trimWithUnknownDurationAllowsOnlyAStartOffset();
    void trimRejectsAStartAfterTheEnd();
    void trimRejectsGarbageTimes();

    // The split mode.
    void splitEvenlyCoversTheRangeExactly();
    void addSegmentHalvesTheSelection();
    void removeSegmentMergesIntoThePrevious();
    void editingABoundaryMovesBothRowsAndClamps();
    void aSplitNeedsAtLeastTwoSegments();
    void theLastEndAndFirstStartAreFixed();
    void suffixDefaultsToKNAndKeepsCustomTitles();

    // The "From tracklist…" helper.
    void fromTracklistFillsTheTable();
    void fromTracklistStartingLateKeepsAnExtraHead();
    void fromTracklistWithNothingToSplitShowsAnError();

private:
    TrimSplitDialog* open(qint64 durationMs, qint64 startMs = 0,
                          qint64 endMs = 0);
    void clickOk(TrimSplitDialog *dialog);
    // The cell's current text (the table is always in sync with the model).
    static QString cellText(QTableWidget *table, int row, int column);

    std::unique_ptr<QTemporaryDir> m_stateDir;
    SettingsManager* m_settings = nullptr;
};
} // namespace

void TrimSplitDialogTest::init()
{
    // A fresh settings file per test (the dialog persists its state
    // there).
    m_stateDir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_stateDir->isValid());
    m_settings = SettingsManager::getInstance();
    m_settings->setSettingsPath(m_stateDir->path() + "/settings.json");
    m_settings->load();
}

void TrimSplitDialogTest::cleanup()
{
    SettingsManager::reset();
}

TrimSplitDialog* TrimSplitDialogTest::open(qint64 durationMs, qint64 startMs,
                                           qint64 endMs)
{
    TrimSplitDialog* dialog = new TrimSplitDialog("Track Title", durationMs,
                                                  startMs, endMs);
    dialog->show();
    return dialog;
}

void TrimSplitDialogTest::clickOk(TrimSplitDialog *dialog)
{
    QPushButton* ok = dialog->findChild<QPushButton*>("okButton");
    QVERIFY(ok != nullptr);
    ok->click();
}

QString TrimSplitDialogTest::cellText(QTableWidget *table, int row, int column)
{
    QTableWidgetItem* item = table->item(row, column);
    return item == nullptr ? QString() : item->text();
}

void TrimSplitDialogTest::trimKeepsTitleAndUsesPrefillWindow()
{
    // A segment row re-split inside its window: the prefill is that
    // window, and an untouched OK trims to exactly it (the title kept —
    // an empty suffix).
    TrimSplitDialog* dialog = open(3600000, 60000, 120000);
    clickOk(dialog);
    QCOMPARE(dialog->result(), int(QDialog::Accepted));
    const QList<TrimSplitDialog::Segment> segments = dialog->segments();
    QCOMPARE(segments.size(), 1);
    QCOMPARE(segments.first().startMs, qint64(60000));
    QCOMPARE(segments.first().endMs, qint64(120000));
    QVERIFY(segments.first().titleSuffix.isEmpty());
    dialog->deleteLater();
}

void TrimSplitDialogTest::trimStartAndEnd()
{
    TrimSplitDialog* dialog = open(3600000);  // a one-hour source
    QLineEdit* start = dialog->findChild<QLineEdit*>("startEdit");
    QLineEdit* end = dialog->findChild<QLineEdit*>("endEdit");
    QVERIFY(start != nullptr && end != nullptr);
    QCOMPARE(start->text(), QString("0:00"));
    QCOMPARE(end->text(), QString("1:00:00"));

    start->setText("1:30");
    end->setText("58:30");
    clickOk(dialog);
    QCOMPARE(dialog->result(), int(QDialog::Accepted));
    const QList<TrimSplitDialog::Segment> segments = dialog->segments();
    QCOMPARE(segments.size(), 1);
    QCOMPARE(segments.first().startMs, qint64(90000));
    QCOMPARE(segments.first().endMs, qint64(3510000));
    dialog->deleteLater();
}

void TrimSplitDialogTest::trimLastComputesTheEnd()
{
    TrimSplitDialog* dialog = open(3600000);
    QCheckBox* check = dialog->findChild<QCheckBox*>("trimLastCheck");
    QLineEdit* last = dialog->findChild<QLineEdit*>("trimLastEdit");
    QLineEdit* end = dialog->findChild<QLineEdit*>("endEdit");
    QVERIFY(check != nullptr && last != nullptr && end != nullptr);

    check->setChecked(true);
    QCOMPARE(last->isEnabled(), true);
    QCOMPARE(end->isReadOnly(), true);
    last->setText("30:00");
    // The end follows duration − trimLast (60:00 − 30:00).
    QCOMPARE(end->text(), QString("30:00"));
    clickOk(dialog);
    QCOMPARE(dialog->result(), int(QDialog::Accepted));
    const QList<TrimSplitDialog::Segment> segments = dialog->segments();
    QCOMPARE(segments.size(), 1);
    QCOMPARE(segments.first().startMs, qint64(0));
    QCOMPARE(segments.first().endMs, qint64(1800000));
    dialog->deleteLater();
}

void TrimSplitDialogTest::trimWithUnknownDurationAllowsOnlyAStartOffset()
{
    // No known length: the end-based options are off, the segment runs to
    // the source's end (endMs == 0).
    TrimSplitDialog* dialog = open(0);
    QLineEdit* start = dialog->findChild<QLineEdit*>("startEdit");
    QLineEdit* end = dialog->findChild<QLineEdit*>("endEdit");
    QCheckBox* check = dialog->findChild<QCheckBox*>("trimLastCheck");
    QToolButton* split = dialog->findChild<QToolButton*>("splitModeButton");
    QVERIFY(start != nullptr && end != nullptr && check != nullptr);
    QVERIFY(split != nullptr);
    QCOMPARE(end->isEnabled(), false);
    QCOMPARE(check->isEnabled(), false);
    QCOMPARE(split->isEnabled(), false);

    start->setText("45");  // "45" alone is not a time: m:ss required
    clickOk(dialog);
    QCOMPARE(dialog->result(), int(QDialog::Rejected));  // still open...
    // ... until the text is a real time.
    QLabel* error = dialog->findChild<QLabel*>("errorLabel");
    QVERIFY(error != nullptr && error->isVisible());
    start->setText("0:45");
    clickOk(dialog);
    QCOMPARE(dialog->result(), int(QDialog::Accepted));
    const QList<TrimSplitDialog::Segment> segments = dialog->segments();
    QCOMPARE(segments.size(), 1);
    QCOMPARE(segments.first().startMs, qint64(45000));
    QCOMPARE(segments.first().endMs, qint64(0));
    dialog->deleteLater();
}

void TrimSplitDialogTest::trimRejectsAStartAfterTheEnd()
{
    TrimSplitDialog* dialog = open(3600000);
    QLineEdit* start = dialog->findChild<QLineEdit*>("startEdit");
    QLineEdit* end = dialog->findChild<QLineEdit*>("endEdit");
    QVERIFY(start != nullptr && end != nullptr);
    start->setText("59:00");
    end->setText("58:00");
    clickOk(dialog);
    QCOMPARE(dialog->result(), int(QDialog::Rejected));  // the dialog stays open
    QLabel* error = dialog->findChild<QLabel*>("errorLabel");
    QVERIFY(error != nullptr && error->isVisible());
    QVERIFY(!error->text().isEmpty());
    dialog->deleteLater();
}

void TrimSplitDialogTest::trimRejectsGarbageTimes()
{
    TrimSplitDialog* dialog = open(3600000);
    QLineEdit* start = dialog->findChild<QLineEdit*>("startEdit");
    QVERIFY(start != nullptr);
    start->setText("not a time");
    clickOk(dialog);
    QCOMPARE(dialog->result(), int(QDialog::Rejected));
    QLabel* error = dialog->findChild<QLabel*>("errorLabel");
    QVERIFY(error != nullptr && error->isVisible());
    dialog->deleteLater();
}

void TrimSplitDialogTest::splitEvenlyCoversTheRangeExactly()
{
    // A 10-minute source split evenly into 4: the segments are
    // consecutive and cover [0, 10:00) exactly (the remainder's ms go to
    // the first).
    TrimSplitDialog* dialog = open(600000);
    QToolButton* split = dialog->findChild<QToolButton*>("splitModeButton");
    QVERIFY(split != nullptr);
    split->click();  // switch to the split mode

    QSpinBox* spin = dialog->findChild<QSpinBox*>("evenCountSpin");
    QPushButton* even = dialog->findChild<QPushButton*>("evenButton");
    QVERIFY(spin != nullptr && even != nullptr);
    spin->setValue(4);
    even->click();

    QTableWidget* table = dialog->findChild<QTableWidget*>("segmentsTable");
    QVERIFY(table != nullptr);
    QCOMPARE(table->rowCount(), 4);

    clickOk(dialog);
    QCOMPARE(dialog->result(), int(QDialog::Accepted));
    const QList<TrimSplitDialog::Segment> segments = dialog->segments();
    QCOMPARE(segments.size(), 4);
    qint64 position = 0;
    for (const TrimSplitDialog::Segment &segment : segments) {
        QCOMPARE(segment.startMs, position);
        QVERIFY(segment.endMs > segment.startMs);
        position = segment.endMs;
    }
    QCOMPARE(position, qint64(600000));  // no gaps, no overlaps
    dialog->deleteLater();
}

void TrimSplitDialogTest::addSegmentHalvesTheSelection()
{
    TrimSplitDialog* dialog = open(120000);  // two minutes
    QToolButton* split = dialog->findChild<QToolButton*>("splitModeButton");
    QVERIFY(split != nullptr);
    split->click();

    QTableWidget* table = dialog->findChild<QTableWidget*>("segmentsTable");
    QPushButton* add = dialog->findChild<QPushButton*>("addSegmentButton");
    QPushButton* remove = dialog->findChild<QPushButton*>("removeSegmentButton");
    QVERIFY(table != nullptr && add != nullptr && remove != nullptr);
    QCOMPARE(table->rowCount(), 1);
    // Nothing selected: the buttons stay off.
    QCOMPARE(add->isEnabled(), false);
    QCOMPARE(remove->isEnabled(), false);

    table->selectRow(0);
    QCOMPARE(add->isEnabled(), true);
    QCOMPARE(remove->isEnabled(), false);  // one row cannot be removed
    add->click();
    QCOMPARE(table->rowCount(), 2);
    QCOMPARE(cellText(table, 0, 0), QString("0:00"));
    QCOMPARE(cellText(table, 0, 1), QString("1:00"));
    QCOMPARE(cellText(table, 1, 0), QString("1:00"));
    QCOMPARE(cellText(table, 1, 1), QString("2:00"));

    clickOk(dialog);
    QCOMPARE(dialog->result(), int(QDialog::Accepted));
    const QList<TrimSplitDialog::Segment> segments = dialog->segments();
    QCOMPARE(segments.size(), 2);
    QCOMPARE(segments.at(0).startMs, qint64(0));
    QCOMPARE(segments.at(0).endMs, qint64(60000));
    QCOMPARE(segments.at(1).startMs, qint64(60000));
    QCOMPARE(segments.at(1).endMs, qint64(120000));
    dialog->deleteLater();
}

void TrimSplitDialogTest::removeSegmentMergesIntoThePrevious()
{
    TrimSplitDialog* dialog = open(120000);
    QToolButton* split = dialog->findChild<QToolButton*>("splitModeButton");
    QVERIFY(split != nullptr);
    split->click();

    QTableWidget* table = dialog->findChild<QTableWidget*>("segmentsTable");
    QPushButton* add = dialog->findChild<QPushButton*>("addSegmentButton");
    QPushButton* remove = dialog->findChild<QPushButton*>("removeSegmentButton");
    QVERIFY(table != nullptr && add != nullptr && remove != nullptr);

    // Three rows: [0, 1:00) [1:00, 2:00) — split the first again.
    table->selectRow(0);
    add->click();
    QCOMPARE(table->rowCount(), 2);
    table->selectRow(1);
    add->click();
    QCOMPARE(table->rowCount(), 3);

    // Removing the middle row merges its span into the previous one.
    table->selectRow(1);
    QCOMPARE(remove->isEnabled(), true);
    remove->click();
    QCOMPARE(table->rowCount(), 2);
    QCOMPARE(cellText(table, 0, 1), QString("1:30"));
    QCOMPARE(cellText(table, 1, 0), QString("1:30"));

    clickOk(dialog);
    QCOMPARE(dialog->result(), int(QDialog::Accepted));
    const QList<TrimSplitDialog::Segment> segments = dialog->segments();
    QCOMPARE(segments.size(), 2);
    QCOMPARE(segments.at(0).endMs, qint64(90000));
    QCOMPARE(segments.at(1).startMs, qint64(90000));
    dialog->deleteLater();
}

void TrimSplitDialogTest::editingABoundaryMovesBothRowsAndClamps()
{
    TrimSplitDialog* dialog = open(120000);  // [0:00, 2:00)
    QToolButton* split = dialog->findChild<QToolButton*>("splitModeButton");
    QVERIFY(split != nullptr);
    split->click();

    QTableWidget* table = dialog->findChild<QTableWidget*>("segmentsTable");
    QPushButton* add = dialog->findChild<QPushButton*>("addSegmentButton");
    QVERIFY(table != nullptr && add != nullptr);
    table->selectRow(0);
    add->click();  // [0:00, 1:00) [1:00, 2:00)
    QCOMPARE(table->rowCount(), 2);

    // Moving row 1's start moves row 0's end with it.
    table->setItem(1, 0, new QTableWidgetItem("1:30"));
    QCOMPARE(cellText(table, 0, 1), QString("1:30"));
    QCOMPARE(cellText(table, 1, 0), QString("1:30"));

    // A boundary out of reach clamps back (row 1's start cannot pass its
    // own end).
    table->setItem(1, 0, new QTableWidgetItem("2:00"));
    QCOMPARE(cellText(table, 1, 0), QString("1:30"));

    // Garbage reverts to the model.
    table->setItem(1, 0, new QTableWidgetItem("soon"));
    QCOMPARE(cellText(table, 1, 0), QString("1:30"));

    clickOk(dialog);
    QCOMPARE(dialog->result(), int(QDialog::Accepted));
    const QList<TrimSplitDialog::Segment> segments = dialog->segments();
    QCOMPARE(segments.size(), 2);
    QCOMPARE(segments.at(0).endMs, qint64(90000));
    QCOMPARE(segments.at(1).startMs, qint64(90000));
    dialog->deleteLater();
}

void TrimSplitDialogTest::aSplitNeedsAtLeastTwoSegments()
{
    // The single whole-range row is not a split yet.
    TrimSplitDialog* dialog = open(120000);
    QToolButton* split = dialog->findChild<QToolButton*>("splitModeButton");
    QVERIFY(split != nullptr);
    split->click();
    clickOk(dialog);
    QCOMPARE(dialog->result(), int(QDialog::Rejected));
    QLabel* error = dialog->findChild<QLabel*>("errorLabel");
    QVERIFY(error != nullptr && error->isVisible());
    dialog->deleteLater();
}

void TrimSplitDialogTest::theLastEndAndFirstStartAreFixed()
{
    TrimSplitDialog* dialog = open(120000);
    QToolButton* split = dialog->findChild<QToolButton*>("splitModeButton");
    QVERIFY(split != nullptr);
    split->click();

    QTableWidget* table = dialog->findChild<QTableWidget*>("segmentsTable");
    QPushButton* add = dialog->findChild<QPushButton*>("addSegmentButton");
    QVERIFY(table != nullptr && add != nullptr);
    table->selectRow(0);
    add->click();  // two rows

    // The range's ends are not editable cells.
    QTableWidgetItem* firstStart = table->item(0, 0);
    QTableWidgetItem* lastEnd = table->item(1, 1);
    QVERIFY(firstStart != nullptr && lastEnd != nullptr);
    QCOMPARE(firstStart->flags() & Qt::ItemIsEditable, Qt::ItemFlags(0));
    QCOMPARE(lastEnd->flags() & Qt::ItemIsEditable, Qt::ItemFlags(0));

    clickOk(dialog);
    QCOMPARE(dialog->result(), int(QDialog::Accepted));
    const QList<TrimSplitDialog::Segment> segments = dialog->segments();
    QCOMPARE(segments.at(0).startMs, qint64(0));
    QCOMPARE(segments.last().endMs, qint64(120000));
    dialog->deleteLater();
}

void TrimSplitDialogTest::suffixDefaultsToKNAndKeepsCustomTitles()
{
    TrimSplitDialog* dialog = open(120000);
    QToolButton* split = dialog->findChild<QToolButton*>("splitModeButton");
    QVERIFY(split != nullptr);
    split->click();

    QTableWidget* table = dialog->findChild<QTableWidget*>("segmentsTable");
    QPushButton* add = dialog->findChild<QPushButton*>("addSegmentButton");
    QVERIFY(table != nullptr && add != nullptr);
    QCOMPARE(cellText(table, 0, 2), QString("1/1"));

    table->selectRow(0);
    add->click();
    QCOMPARE(cellText(table, 0, 2), QString("1/2"));
    QCOMPARE(cellText(table, 1, 2), QString("2/2"));

    // A typed title wins (the k/N default is gone for that row).
    table->setItem(1, 2, new QTableWidgetItem("Outro"));
    QCOMPARE(cellText(table, 1, 2), QString("Outro"));

    clickOk(dialog);
    QCOMPARE(dialog->result(), int(QDialog::Accepted));
    const QList<TrimSplitDialog::Segment> segments = dialog->segments();
    QCOMPARE(segments.size(), 2);
    QCOMPARE(segments.at(0).titleSuffix, QString("1/2"));
    QCOMPARE(segments.at(1).titleSuffix, QString("Outro"));
    dialog->deleteLater();
}

void TrimSplitDialogTest::fromTracklistFillsTheTable()
{
    TrimSplitDialog* dialog = open(600000);
    QToolButton* split = dialog->findChild<QToolButton*>("splitModeButton");
    QVERIFY(split != nullptr);
    split->click();

    QPushButton* tracklist =
        dialog->findChild<QPushButton*>("tracklistButton");
    QVERIFY(tracklist != nullptr);
    tracklist->click();

    TracklistDialog* helper = dialog->findChild<TracklistDialog*>();
    QVERIFY(helper != nullptr);
    helper->findChild<QPlainTextEdit*>("tracklistInput")->setPlainText(
        QStringLiteral("0:00 Intro\n2:00 Second\n4:00 Third\n"));
    helper->findChild<QPushButton*>("okButton")->click();

    // The table: the parsed times the boundaries, the names the titles,
    // the last segment to the range's end.
    QTableWidget* table = dialog->findChild<QTableWidget*>("segmentsTable");
    QCOMPARE(table->rowCount(), 3);
    QCOMPARE(cellText(table, 0, 0), QString("0:00"));
    QCOMPARE(cellText(table, 0, 2), QString("Intro"));
    QCOMPARE(cellText(table, 1, 2), QString("Second"));
    QCOMPARE(cellText(table, 2, 1), QString("10:00"));

    const QList<TrimSplitDialog::Segment> segments = dialog->segments();
    QCOMPARE(segments.size(), 3);
    QCOMPARE(segments.at(0).startMs, qint64(0));
    QCOMPARE(segments.at(0).endMs, qint64(120000));
    QCOMPARE(segments.at(0).titleSuffix, QString("Intro"));
    QCOMPARE(segments.at(2).endMs, qint64(600000));
    QCOMPARE(segments.at(2).titleSuffix, QString("Third"));
    dialog->deleteLater();
}

void TrimSplitDialogTest::fromTracklistStartingLateKeepsAnExtraHead()
{
    // A tracklist whose first time is after the range's start: the head
    // before it stays an extra (untitled, k/N) segment — the partition
    // stays gapless.
    TrimSplitDialog* dialog = open(600000);
    dialog->findChild<QToolButton*>("splitModeButton")->click();
    dialog->findChild<QPushButton*>("tracklistButton")->click();
    TracklistDialog* helper = dialog->findChild<TracklistDialog*>();
    QVERIFY(helper != nullptr);
    helper->findChild<QPlainTextEdit*>("tracklistInput")->setPlainText(
        QStringLiteral("5:00 Only\n"));
    helper->findChild<QPushButton*>("okButton")->click();

    QTableWidget* table = dialog->findChild<QTableWidget*>("segmentsTable");
    QCOMPARE(table->rowCount(), 2);
    QCOMPARE(cellText(table, 0, 0), QString("0:00"));
    QCOMPARE(cellText(table, 0, 1), QString("5:00"));
    QCOMPARE(cellText(table, 0, 2), QString("1/2"));
    QCOMPARE(cellText(table, 1, 2), QString("Only"));
    dialog->deleteLater();
}

void TrimSplitDialogTest::fromTracklistWithNothingToSplitShowsAnError()
{
    // A single timestamp inside the range: nothing to partition — the
    // error shows and the table stays as it was.
    TrimSplitDialog* dialog = open(600000, 300000);  // the range 5:00–10:00
    dialog->findChild<QToolButton*>("splitModeButton")->click();
    dialog->findChild<QPushButton*>("tracklistButton")->click();
    TracklistDialog* helper = dialog->findChild<TracklistDialog*>();
    QVERIFY(helper != nullptr);
    helper->findChild<QPlainTextEdit*>("tracklistInput")->setPlainText(
        QStringLiteral("5:00 Only\n"));
    helper->findChild<QPushButton*>("okButton")->click();

    QTableWidget* table = dialog->findChild<QTableWidget*>("segmentsTable");
    QCOMPARE(table->rowCount(), 1);
    QLabel* error = dialog->findChild<QLabel*>("errorLabel");
    QVERIFY(error != nullptr);
    QVERIFY(error->isVisible());
    dialog->deleteLater();
}

QTEST_MAIN(TrimSplitDialogTest)
#include "trimsplitdialog_test.moc"
