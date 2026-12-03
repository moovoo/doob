#ifndef LISTEXPANDER_H
#define LISTEXPANDER_H

#include <QHash>
#include <QList>
#include <QSet>
#include <QUrl>

#include <functional>

#include "sourceprovider.h"

// Asks the claiming providers of a batch of pasted sources for the
// collections their links reference. A pasted link may reference a
// collection (a list): the provider is asked for the collection's videos
// (asynchronously) and the user confirms per video in the import
// wizard's review; a confirmed video replaces its list link.
class ListExpander : public QObject
{
    Q_OBJECT
public:
    explicit ListExpander(QObject *parent = nullptr) : QObject(parent) {}

    // Invoked on the GUI thread for every claimed url, as its fetchList
    // answers — with the entries (empty when the url references no
    // collection).
    using EachDiscovered =
        std::function<void(const QUrl &, const SourceProvider::ListEntries &)>;
    // Invoked on the GUI thread exactly once, after every fetch has been
    // started and answered, with the urls (keyed by their string form)
    // that reference a non-empty collection; urls without a claiming
    // provider (local files, plain stream URLs) never appear.
    using Discovered =
        std::function<void(const QHash<QString, SourceProvider::ListEntries> &)>;

    // Asks the claiming provider of every url for the collection the url
    // references.
    void discover(const QList<QUrl> &urls, const EachDiscovered &each,
                  const Discovered &done);
};

#endif // LISTEXPANDER_H
