#include <QtTest>

#include "listexpander.h"
#include "sourcemanager.h"
#include "trackmetadata.h"

namespace {

using ListEntries = SourceProvider::ListEntries;
using ListVideo = SourceProvider::ListVideo;

// A provider that claims the URLs it is told to and answers a fetchList
// with the configured entries for the configured list URLs (synchronously
// — the contract only requires the callback on the GUI thread).
class ListProvider : public SourceProvider
{
    Q_OBJECT
public:
    explicit ListProvider(QObject *parent = nullptr) : SourceProvider(parent) {}

    QString id() const override { return QStringLiteral("listtest"); }
    QString title() const override { return QStringLiteral("List Test"); }
    bool accepts(const QUrl &url) const override
    {
        return m_urls.contains(url.toString());
    }
    void fetchMetadata(const QUrl &url, MetadataCallback cb) override
    {
        Q_UNUSED(url);
        cb(TrackMeta());
    }
    void fetchList(const QUrl &url, const ListCallback &cb) override
    {
        const auto it = m_lists.constFind(url.toString());
        cb(it == m_lists.constEnd() ? ListEntries() : it.value());
    }

    QStringList m_urls;
    QHash<QString, ListEntries> m_lists;
};

class ListExpanderTest : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();

    void discoverReturnsOnlyListUrls();
    void discoverWithoutClaimantsIsEmpty();
    void discoverReportsEachClaimedUrl();

private:
    ListProvider m_provider{this};
};

void ListExpanderTest::init()
{
    SourceManager::getInstance()->clear();
    m_provider.m_urls.clear();
    m_provider.m_lists.clear();
}

void ListExpanderTest::cleanup()
{
    SourceManager::getInstance()->clear();
}

void ListExpanderTest::discoverReturnsOnlyListUrls()
{
    const QUrl listUrl("https://music.example.com/watch?v=1&list=L1");
    const QUrl plainUrl("https://music.example.com/watch?v=2");
    m_provider.m_urls = { listUrl.toString(), plainUrl.toString() };
    ListEntries list;
    list.title = "The List";
    list.videos = { ListVideo(QUrl("https://music.example.com/watch?v=1")),
                    ListVideo(QUrl("https://music.example.com/watch?v=3")), };
    m_provider.m_lists[listUrl.toString()] = list;
    QVERIFY(SourceManager::getInstance()->registerProvider(&m_provider));

    QHash<QString, SourceProvider::ListEntries> found;
    bool done = false;
    ListExpander expander;
    // The local file has no claiming provider and never appears.
    expander.discover({ listUrl, plainUrl,
                        QUrl::fromLocalFile("/nonexistent.mp3"), },
                      [](const QUrl &, const ListEntries &) {},
                      [&found, &done](const auto &lists) {
                          found = lists;
                          done = true;
                      });
    QVERIFY(done);
    QCOMPARE(found.size(), 1);
    QVERIFY(found.contains(listUrl.toString()));
    QCOMPARE(found.value(listUrl.toString()).title, QString("The List"));
    QCOMPARE(found.value(listUrl.toString()).videos.size(), 2);
}

void ListExpanderTest::discoverWithoutClaimantsIsEmpty()
{
    QHash<QString, SourceProvider::ListEntries> found;
    bool done = false;
    ListExpander expander;
    expander.discover({ QUrl("https://example.com/audio/stream.mp3") },
                      [](const QUrl &, const ListEntries &) {},
                      [&found, &done](const auto &lists) {
                          found = lists;
                          done = true;
                      });
    QVERIFY(done);
    QVERIFY(found.isEmpty());
}

void ListExpanderTest::discoverReportsEachClaimedUrl()
{
    const QUrl listUrl("https://music.example.com/watch?v=1&list=L1");
    const QUrl plainUrl("https://music.example.com/watch?v=2");
    m_provider.m_urls = { listUrl.toString(), plainUrl.toString() };
    ListEntries list;
    list.videos = { ListVideo(QUrl("https://music.example.com/watch?v=1")) };
    m_provider.m_lists[listUrl.toString()] = list;
    QVERIFY(SourceManager::getInstance()->registerProvider(&m_provider));

    // every claimed url is reported as it answers — with empty entries
    // when it references no collection (the wizard starts the plain
    // source's metadata fetch from there).
    QList<QUrl> reported;
    QHash<QString, bool> nonEmpty;
    ListExpander expander;
    expander.discover({ listUrl, plainUrl },
                      [&reported, &nonEmpty](const QUrl &url,
                                             const ListEntries &entries) {
                          reported.append(url);
                          nonEmpty[url.toString()] = !entries.isEmpty();
                      },
                      [](const auto &) {});
    QCOMPARE(reported.size(), 2);
    QCOMPARE(nonEmpty.value(listUrl.toString()), true);
    QCOMPARE(nonEmpty.value(plainUrl.toString()), false);
}

} // namespace

QTEST_MAIN(ListExpanderTest)
#include "listexpander_test.moc"
