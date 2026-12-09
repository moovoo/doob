#include <QtTest>

#include "settingsmanager.h"
#include "tracklistdialog.h"

#include <QLabel>
#include <QLineEdit>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QTemporaryDir>

#include <memory>

namespace {
// The tracklist parser and its dialog: pure string work — the parser is
// exercised directly, the dialog through its objectNames (a programmatic
// click on OK runs the same validation a mouse click would).
class TracklistDialogTest : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();

    // The parser.
    void autoRecognisesTheUsualShapes();
    void autoSortsAndDedupes();
    void autoSkipsLinesWithoutATime();
    void regexUsesTheNamedGroups();
    void regexRejectsABadPattern();
    void regexNeedsAStartGroup();

    // The dialog.
    void okParsesAndCloses();
    void okWithNoTimestampsKeepsTheDialogOpen();
    void regexModeSwitchesTheParser();

    // The live highlights.
    void highlightsFollowTheMatches();
    void highlightsFollowTheRegex();

private:
    TracklistDialog* open();
    void setText(TracklistDialog* dialog, const QString& text);

    std::unique_ptr<QTemporaryDir> m_stateDir;
    SettingsManager* m_settings = nullptr;
};
} // namespace

void TracklistDialogTest::init()
{
    // A fresh settings file per test (the dialog persists its state
    // there).
    m_stateDir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_stateDir->isValid());
    m_settings = SettingsManager::getInstance();
    m_settings->setSettingsPath(m_stateDir->path() + "/settings.json");
    m_settings->load();
}

void TracklistDialogTest::cleanup()
{
    SettingsManager::reset();
}

TracklistDialog* TracklistDialogTest::open()
{
    TracklistDialog* dialog = new TracklistDialog();
    dialog->show();
    return dialog;
}

void TracklistDialogTest::setText(TracklistDialog* dialog,
                                  const QString& text)
{
    QPlainTextEdit* input = dialog->findChild<QPlainTextEdit*>("tracklistInput");
    QVERIFY(input != nullptr);
    input->setPlainText(text);
}

void TracklistDialogTest::autoRecognisesTheUsualShapes()
{
    // The usual shapes: a leading time with optional dashes/colons, a
    // trailing time, hours and minutes.
    const QList<TracklistDialog::Entry> entries =
        TracklistDialog::parseAuto(QStringLiteral(
            "0:00 Intro\n"
            "1:23 - Second track\n"
            "Third song  4:56\n"
            "1:02:03 Hours and minutes\n"));
    QCOMPARE(entries.size(), 4);
    // Ascending time order (the text's order here).
    QCOMPARE(entries.at(0).startMs, qint64(0));
    QCOMPARE(entries.at(0).title, QStringLiteral("Intro"));
    QCOMPARE(entries.at(1).startMs, qint64(83000));
    QCOMPARE(entries.at(1).title, QStringLiteral("Second track"));
    QCOMPARE(entries.at(2).startMs, qint64(296000));
    QCOMPARE(entries.at(2).title, QStringLiteral("Third song"));
    QCOMPARE(entries.at(3).startMs, qint64(3723000));
    QCOMPARE(entries.at(3).title, QStringLiteral("Hours and minutes"));
}

void TracklistDialogTest::autoSortsAndDedupes()
{
    // Out-of-order lines come back ascending; the same time twice is
    // kept once (the first occurrence wins).
    const QList<TracklistDialog::Entry> entries = TracklistDialog::parseAuto(
        QStringLiteral("2:00 B\n0:00 A\n2:00 B again\n1:00 C\n"));
    QCOMPARE(entries.size(), 3);
    QCOMPARE(entries.at(0).startMs, qint64(0));
    QCOMPARE(entries.at(0).title, QStringLiteral("A"));
    QCOMPARE(entries.at(1).startMs, qint64(60000));
    QCOMPARE(entries.at(1).title, QStringLiteral("C"));
    QCOMPARE(entries.at(2).startMs, qint64(120000));
    QCOMPARE(entries.at(2).title, QStringLiteral("B"));
}

void TracklistDialogTest::autoSkipsLinesWithoutATime()
{
    // A line without a time is not a track row (a note, a title line).
    const QList<TracklistDialog::Entry> entries = TracklistDialog::parseAuto(
        QStringLiteral("Intro\n1:00 Track\n(official video)\nno time here\n"));
    QCOMPARE(entries.size(), 1);
    QCOMPARE(entries.at(0).startMs, qint64(60000));
    QCOMPARE(entries.at(0).title, QStringLiteral("Track"));
}

void TracklistDialogTest::regexUsesTheNamedGroups()
{
    // The custom pattern's named groups: the time and the name.
    QString problem;
    const QList<TracklistDialog::Entry> entries = TracklistDialog::parseRegex(
        QStringLiteral("0:00 - Alpha\n3:30 - Beta\n"),
        QStringLiteral(R"((?<start>\d+:\d+)\s*-\s*(?<title>.+))"), &problem);
    QVERIFY(problem.isEmpty());
    QCOMPARE(entries.size(), 2);
    QCOMPARE(entries.at(0).startMs, qint64(0));
    QCOMPARE(entries.at(0).title, QStringLiteral("Alpha"));
    QCOMPARE(entries.at(1).startMs, qint64(210000));
    QCOMPARE(entries.at(1).title, QStringLiteral("Beta"));
}

void TracklistDialogTest::regexRejectsABadPattern()
{
    QString problem;
    const QList<TracklistDialog::Entry> entries = TracklistDialog::parseRegex(
        QStringLiteral("0:00 - Alpha"), QStringLiteral("("), &problem);
    QVERIFY(entries.isEmpty());
    QVERIFY(!problem.isEmpty());
}

void TracklistDialogTest::regexNeedsAStartGroup()
{
    // A pattern without the (?<start>…) group cannot name the boundary.
    QString problem;
    const QList<TracklistDialog::Entry> entries = TracklistDialog::parseRegex(
        QStringLiteral("0:00 - Alpha"), QStringLiteral(R"(\d+:\d+)"),
        &problem);
    QVERIFY(entries.isEmpty());
    QVERIFY(problem.contains(QStringLiteral("start")));
}

void TracklistDialogTest::okParsesAndCloses()
{
    TracklistDialog* dialog = open();
    setText(dialog, QStringLiteral("0:00 Intro\n2:00 Second\n5:00 Third\n"));
    // The live preview counts the parse.
    QLabel* preview = dialog->findChild<QLabel*>("previewLabel");
    QVERIFY(preview != nullptr);
    QVERIFY(preview->text().contains(QStringLiteral("3 tracks")));

    dialog->findChild<QPushButton*>("okButton")->click();
    QCOMPARE(dialog->result(), int(QDialog::Accepted));
    QCOMPARE(dialog->entries().size(), 3);
    QCOMPARE(dialog->entries().at(1).startMs, qint64(120000));
    QCOMPARE(dialog->entries().at(1).title, QStringLiteral("Second"));
}

void TracklistDialogTest::okWithNoTimestampsKeepsTheDialogOpen()
{
    TracklistDialog* dialog = open();
    setText(dialog, QStringLiteral("no timestamps at all"));
    dialog->findChild<QPushButton*>("okButton")->click();
    // The failed parse keeps the dialog open with the reason shown.
    QVERIFY(dialog->isVisible());
    QLabel* error = dialog->findChild<QLabel*>("errorLabel");
    QVERIFY(error != nullptr);
    QVERIFY(error->isVisible());
    QVERIFY(dialog->entries().isEmpty());
}

void TracklistDialogTest::regexModeSwitchesTheParser()
{
    TracklistDialog* dialog = open();
    QRadioButton* regexMode = dialog->findChild<QRadioButton*>("regexModeRadio");
    QVERIFY(regexMode != nullptr);
    regexMode->click();
    QLineEdit* pattern = dialog->findChild<QLineEdit*>("patternEdit");
    QVERIFY(pattern != nullptr);
    QVERIFY(pattern->isEnabled());
    pattern->setText(QStringLiteral(R"((?<start>\d+:\d+)\s*-\s*(?<title>.+))"));
    setText(dialog, QStringLiteral("1:00 - Alpha\n2:00 - Beta\n"));
    dialog->findChild<QPushButton*>("okButton")->click();
    QCOMPARE(dialog->result(), int(QDialog::Accepted));
    QCOMPARE(dialog->entries().size(), 2);
    QCOMPARE(dialog->entries().at(0).title, QStringLiteral("Alpha"));
    QCOMPARE(dialog->entries().at(1).title, QStringLiteral("Beta"));
}

void TracklistDialogTest::highlightsFollowTheMatches()
{
    TracklistDialog* dialog = open();
    setText(dialog, QStringLiteral("0:00 Intro\nno time here\n2:00 - B\n"));
    QPlainTextEdit* input =
        dialog->findChild<QPlainTextEdit*>("tracklistInput");
    QVERIFY(input != nullptr);
    // Two matched lines: each gets the line's band and the time token's
    // step (two extra selections per line).
    QCOMPARE(input->extraSelections().size(), 4);
    // The highlight derives from the field's own colors — a step away
    // from the base, not a fixed hue.
    const QColor base = input->palette().color(QPalette::Base);
    const QColor background =
        input->extraSelections().last().format.background().color();
    QVERIFY(background.isValid());
    QVERIFY(background != base);
    // An unmatched text clears them.
    setText(dialog, QStringLiteral("nothing matches"));
    QCOMPARE(input->extraSelections().size(), 0);
}

void TracklistDialogTest::highlightsFollowTheRegex()
{
    TracklistDialog* dialog = open();
    dialog->findChild<QRadioButton*>("regexModeRadio")->click();
    QLineEdit* pattern = dialog->findChild<QLineEdit*>("patternEdit");
    QVERIFY(pattern != nullptr);
    pattern->setText(QStringLiteral(R"((?<start>\d+:\d+)\s*-\s*(?<title>.+))"));
    setText(dialog, QStringLiteral("0:00 - Alpha\n2:00 - Beta\n"));
    QPlainTextEdit* input =
        dialog->findChild<QPlainTextEdit*>("tracklistInput");
    QVERIFY(input != nullptr);
    QCOMPARE(input->extraSelections().size(), 4);
    // A pattern that matches nothing clears the highlights.
    pattern->setText(QStringLiteral(R"((?<start>\d+:\d+)\s*\+\s*(?<title>.+))"));
    QCOMPARE(input->extraSelections().size(), 0);
    // An invalid pattern clears them too (the parse failed).
    pattern->setText(QStringLiteral("("));
    QCOMPARE(input->extraSelections().size(), 0);
}

QTEST_MAIN(TracklistDialogTest)
#include "tracklistdialog_test.moc"
