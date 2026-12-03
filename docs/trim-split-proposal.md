# Proposal: trim & split of a single source into multiple tracks

Status: implemented on `feature/trim-split` (the feature branch for this
proposal; the design below is what landed — see docs/components.md,
docs/persistence.md and docs/plugins.md for the running contracts).

A pasted link is sometimes not one track — an "album" video is the whole
record split by timecodes. The goal: when importing such a source (into the
library or a playlist), the user can **trim** it (skip X seconds at the
start / cut Y seconds at the end) or **split** it into N tracks, each an
item of its own that points at the same underlying media and plays only its
window — the player seeks to the window start automatically and stops at
the window end (assuming the active driver can).

## 1. What the investigation found

### The import path today

- The "Add by URL..." wizard (`urlimportdialog.{h,cpp}`, shared plumbing in
  `urlwizard.{h,cpp}`) is three stages: **input** (pasted lines) →
  **working** (each claiming provider's `fetchList` for collection links,
  then `fetchMetadata` for plain sources — nothing persisted) → **review**
  (checkable rows with title/artist/album/duration, a filter, select
  all/none, and a per-row context menu with one entry today: "Edit
  metadata…", single or bulk, via the file-local `MetadataEditDialog`).
- Confirmation fires `sourcesConfirmed(QList<QUrl> sources, SourceMeta
  metadata)`, where `SourceMeta = QHash<QString, TrackMeta>` keyed by the
  **source string**. The sinks: `currentplaylistwidget.cpp` and
  `playlistswidget.cpp` call `PlaylistManager::importSources(playlistId,
  sources, index)`; `librarywidget.cpp` calls
  `LibraryManager::addFiles(sources, metadata)`.
- Both managers funnel into the store's import primitive
  `MediaItemStore::ensureItem(source, meta)`: a hit (the store already
  holds the source) is reused as-is; a miss creates an item (kind Local /
  Plugin / Remote via `SourceManager::classify`).

### How items are keyed — and why URL params don't work as the key

The original idea was to key split tracks by the URL with extra arguments
(`https://youtu.be/xyz?x-doob-seek=123&x-doob-trim=456`). That fights three
load-bearing decisions in the current design:

1. **Provider canonicalization.** `MediaItemStore::normalizedSource()` runs
   *every* non-local source — at both lookup and insert time — through the
   claiming provider's `canonicalUrl()`. Its documented purpose is exactly
   to strip incidental query arguments so "a re-pasted link with extra
   arguments hits the same item" (`sourceprovider.h`).
   `TubeMusicProvider::canonicalUrl` keeps only `v=` and drops everything
   else — an `x-doob-*` URL would normalize back onto the whole-video item,
   and `insert()` (duplicate key) or `ensureItem()` (returns the existing
   whole-track item) would silently refuse the split. Making it work means
   teaching every provider — present and future — to preserve doob-internal
   arguments: a core concern leaking into each plugin's ABI behavior.
2. **The stored source is the shareable form.** `source` is `UNIQUE` in
   `media_items`, the `m_bySource` map's key, what views display and what
   `shareableUrl()` returns by default. A URL carrying doob-internal
   parameters is not shareable outside doob and pollutes every string-based
   operation (display, dedup, metadata matching in `addFiles`).
3. **The item already carries typed fields for exactly this.** The store's
   row has one column per standard field; a window is two more of the same
   shape, not a URL decoration.

So the proposal keeps the stored source **canonical** (what it is today) and
makes the window first-class data on the item, with the store key becoming
*(source, start, end)* — which delivers exactly what the URL-param scheme
was after: several items pointing at the same file, each playing its own
slice.

### The playback path today

- `PlaybackManager::playItem(item)` is provider-aware: the item's provider
  (looked up by the id recorded at import) may switch in its own driver and
  resolves the stored source to a stream URL **asynchronously**
  (`resolvePlayback`) — for tubemusic that is `yt-dlp --get-url` per play
  ("stream" mode) or a cached local file keyed by video id ("download"
  mode). The resolution lands in `startPlayback`, which calls
  `m_player->play(playable)` with the **full MediaItem** (only `source`
  replaced by the stream URL). So *any* field on `MediaItem` already reaches
  the active driver at play time — no change to the resolution path is
  needed for a window to travel.
- The FFmpeg driver (`plugins/ffmpeg`) is further along than it looks:
  - `DecodeWorker::start(..., initialOffsetMs)` **already supports starting
    a decode from an offset** (today used to re-decode a "corpse" after a
    seek in the play-out window); `FFmpegPlayer::play` just passes 0.
  - The decode loop (`decodeToEos`) is a plain packet loop that emits `eos`
    at the end; the player's boundary/gapless accounting (ring read counts,
    `framesWritten()`) keys off "the worker stopped writing" + the ring tail
    playing out — so **a worker that stops decoding at the window end and
    emits `eos` through the normal path makes early-stop work with no
    changes to the boundary machinery** (all frames in the ring are inside
    the window).
  - Caveats: `FFmpegPlayer::setPositionMs` / pause re-decode treat the
    position as **source-absolute** (`DecodeWorker::doSeek` rescales ms into
    the source timeline) — with a window, item-relative positions must be
    anchored by the window start. And a **gated** (gapless-queued) worker
    may not initial-seek: its seek drain would take the *shared* ring mid
    pre-roll (`decodeworker.h` documents this as a caller invariant). The
    designed degradation exists for exactly this: `queueNext` answering
    false makes the manager end the current item plainly and play the armed
    item itself — "a gap, never a stuck state".
- Capability pattern: optional driver features are virtuals with defaults
  (`supportsVolume()`, `supportsGapless()`, ...). A window is the same
  shape: drivers without it keep the default and simply play the whole
  source (documented degradation, like a driver without volume support).

### Display

- Views read `item.durationMs` for the duration column; MPRIS reports
  `item.durationMs * 1000`; the position slider follows the driver's
  `positionChanged`/`durationChanged` through the manager. A windowed item
  needs an **effective duration** (`end - start`, clamped by the source
  duration) everywhere, and the FFmpeg driver should report the clamped
  duration so the slider and the gapless arm (`maybeArmGapless` uses
  `m_player->durationMs()` for its "final lead") work on the window.

## 2. Data model

### `MediaItem` (mediaitem.h)

Add two fields, stored like every other standard field:

```cpp
// The playback window inside the source, in source time (ms): the item
// plays [startMs, endMs) — startMs is skipped on start, endMs is where
// it stops. endMs == 0 means "to the end of the source". Both zero is
// the whole source (the default; every existing item).
qint64 startMs = 0;
qint64 endMs = 0;
```

- A derived helper, used by views/MPRIS/dialogs:
  `effectiveDurationMs()` — `endMs > 0 ? min(endMs, durationMs) - startMs
  : (durationMs > startMs ? durationMs - startMs : durationMs)`, floored at
  0. (`durationMs` stays the **source's** real duration from tags/provider;
  the window is never folded into it.)
- Round-trip them in `toVariantMap()`/`fromVariantMap()` for consistency
  with the other fields (the persistence itself is columns, not the map).

### The store (mediaitemstore.{h,cpp})

The identity of an item becomes **(source, startMs, endMs)**:

- In-memory: `m_bySource`'s key string gains the window, e.g.
  `source.toString() + '|' + QString::number(startMs) + ':' +
  QString::number(endMs)` — one helper builds it (insert, remove, update,
  find). Two segments of the same source coexist; a third insert with an
  already-used (source, start, end) is refused like today's duplicate.
- `ensureItem(source, meta)` keeps its meaning: the **whole** item
  ([0, 0)) — all existing call sites (library adds, playlist imports,
  CLI) are untouched. A windowed variant takes the window:
  `ensureItem(source, meta, startMs, endMs)` (a hit on that exact segment
  is reused as-is — re-importing the same split stays idempotent; a
  different window creates a sibling item).
- `findBySource(source)` keeps its meaning for existing callers
  (`PlaylistManager::sourceOwner`, `LibraryManager`): it answers "the whole
  item for this source". A windowed lookup (`findSegment`) is added where
  needed.
- New primitive `setWindow(quint64 id, qint64 startMs, qint64 endMs)`:
  re-keys the item **in place** — one transaction moves the row from the
  old key to the new (id stable, so every playlist row keeps resolving),
  refuses on a collision with an existing segment. This is what makes
  post-import "adjust my split" possible without deleting/re-adding items.
  (`updateItem` stays metadata-only: source *and* window are identity.)

### Database schema (items component, v3)

`media_items.source` is `UNIQUE` today; SQLite cannot drop a table
constraint in place, so the v3 migration **rebuilds** the table inside one
migration transaction (the mechanism's contract — each step is its own
transaction with the version bump, a failed step rolls back and retries on
next open):

1. `CREATE TABLE media_items_v3 (...)` — same columns plus
   `start_ms INTEGER NOT NULL DEFAULT 0` and
   `end_ms INTEGER NOT NULL DEFAULT 0`, with
   `UNIQUE (source, start_ms, end_ms)` instead of `UNIQUE (source)`.
2. Copy rows (`SELECT ... , 0, 0 FROM media_items`).
3. Drop the old table, rename, re-create the indexes (the v1 index list).

`item_meta`/`item_artwork` are untouched (they key on id). Following the
persistence doc's convention, the test crafts a v2 database by hand and
asserts the migration lands it at v3 with the window columns zeroed. The
C++<->column mapping (`bindItemFields`, the field list comment "the 24
metadata fields") grows to 26 — DDL, statements and the list move together.

## 3. Import path (wizard → managers)

### The confirmed payload becomes entry-based

Several segments share one URL, so a `QList<QUrl>` cannot name them. A new
small value type (in `trackmetadata.h` or its own header):

```cpp
struct ImportEntry
{
    QUrl url;
    qint64 startMs = 0;
    qint64 endMs = 0;   // 0 = to the end of the source
    QString key() const;  // url string + window, like the store's key
};
```

- `UrlImportDialog::sourcesConfirmed` becomes
  `sourcesConfirmed(const QList<ImportEntry> &entries, const SourceMeta
  &metadata)`, and `SourceMeta` is keyed by **entry key** (a plain source
  keeps working: its key is the url string with the default window).
- `UrlWizard::setSink` and the three sinks (`currentplaylistwidget.cpp`,
  `playlistswidget.cpp`, `librarywidget.cpp`) follow.
- Managers grow the entry-based forms; the URL-only overloads stay as thin
  wrappers (whole items), so the CLI/drop paths are untouched:
  - `PlaylistManager::importSources(playlistId, entries, index)` — the
    import cursor/pending machinery keys on entry key instead of url
    string; `ensureItem` is called with the entry's window.
  - `LibraryManager::addFiles(entries, metadata)` — same split by kind as
    today; a windowed provider source imports straight from the provided
    metadata like an unwindowed one (the wizard already read it).
- Dedup semantics: same url+window → the store reuses the item (a playlist
  row is still appended — playlists never dedup rows); different window on
  a known source → a new sibling item.

### The wizard's review stage

- `Row` gains `startMs`/`endMs`; the row's key (`Qt::UserRole` data, used
  by `checkedKeys()`/`sourceMeta()`/the edit bookkeeping) becomes the entry
  key so two segments of one URL never collide.
- The row context menu (`onTreeContextMenu`) gains a second entry, **"Split
  / Trim…"** — single rows only (a bulk split is meaningless; the existing
  "Edit metadata…" keeps its bulk behavior). Failed rows and section heads
  are excluded as today.
- Splitting a row **replaces it in the review tree with N checked rows**
  (one per segment), each carrying: the source's duration clamped to its
  window, a default title `"<original title> — k/N"` (still editable via
  the existing "Edit metadata…"), the shared thumbnail/art. The user can
  then uncheck segments they don't want before Add — no second mechanism.
- Rows without a known duration (`durationMs == 0`, e.g. a live stream)
  offer only the start-offset part of the dialog (see below); end-based
  options are disabled with a tooltip.

### The "Split / Trim" dialog (high level, user view)

A small modal (its own `trimsplitdialog.{h,cpp}` — it will be reused by the
post-import row menus in phase 2, so it is not file-local like
`MetadataEditDialog`; it takes a title, the source duration in ms, and the
current window as its prefill, and answers with a list of (startMs, endMs)
segments plus per-segment title suffixes).

Header: the track's title and its total length ("Album Video — 58:12").

Two modes, one row of toggle buttons at the top:

1. **Trim** (the result is one segment):
   - "Start at:" a time field, prefilled `00:00` (equivalently "skip the
     first X seconds" — one field, two readings; the label shows both).
   - "End at:" a time field, prefilled with the source duration, plus a
     convenience checkbox "trim last [mm:ss]" that computes it.
   - A live summary line under the fields: "Resulting length: 57:30".
2. **Split into multiple** (the result is N ≥ 2 segments): a compact table,
   columns **Start | End | Title**, prefilled with the single whole-track
   row; per-row time fields and an editable title suffix (default `k/N`);
   buttons: "+ Add segment after" (new row starts where the previous ends),
   "− Remove segment", "Split evenly into [N]…" (distributes the selected
   range). Segments are a **consecutive partition** of one chosen range —
   no overlaps, no gaps in v1 (the next row's start is pinned to the
   previous row's end; only the boundaries move).

Validation on OK: `0 ≤ start < end ≤ duration` per segment (times entered
as mm:ss or h:mm:ss), segments consecutive. Cancel/escape discards. The
dialog needs no network and no player — it is pure arithmetic over a
duration the wizard already has, so it is fully testable offscreen.

Resulting workflow for the motivating case: paste the album link → review
shows one row "Album Video (58:12)" → right-click → "Split / Trim…" →
"Split into multiple", add boundaries at the timecodes (or split evenly) →
OK → the row becomes 12 checked rows "Album — 1/12" … with per-track
lengths → Add. Each lands as its own item (same canonical source, its own
window), plays from its start and stops at its end; in the library's group
trees they sit together under the same artist/album like a real album.

## 4. Playback

### Driver contract (audioplayer.h)

One optional capability, the `supportsVolume()` pattern:

```cpp
// The playback window (MediaItem::startMs/endMs): a driver with it starts
// at the window and stops at its end; one without keeps the default and
// plays the whole source from the top (the documented degradation).
virtual bool supportsPlaybackWindow() const { return false; }
```

`play(item)` already receives the full item — that is the entire plumbing.
No change to `PlaybackManager::playItem`/`startPlayback`/`resolvePlayback`:
tubemusic resolves the same canonical source (its per-play stream URL, or
the cache file — **the cache is keyed by video id and is shared for free
across all segments of one video**) and hands the item, window included, to
the FFmpeg driver.

### FFmpeg driver (plugins/ffmpeg)

- `DecodeWorker::start(...)` gains a `stopAtMs` (source-absolute; 0 = run
  to the container end). In `decodeToEos`, once the decoded source time
  reaches it, break out and take the **normal eos path** (`m_eosSeen`,
  `emit eos()`) — the player's boundary, gapless gate and
  `framesWritten()` accounting then treat the window end exactly like a
  track end; everything already in the ring is inside the window, so the
  tail plays out cleanly. (Track the decoded time from packet pts,
  rescaled like `doSeek` does; a few frames of overshoot are acceptable.)
- `FFmpegPlayer::play(item)`: start the worker with
  `initialOffsetMs = item.startMs` (the parameter exists and already
  re-anchors the segment through the initial-seek drain) and
  `stopAtMs = item.endMs`; remember the current window in a member.
  Position then runs from 0 over the window, as today's re-decode path
  does.
- **Seek/pause anchoring**: `setPositionMs` clamps to
  `[0, effectiveEnd - 1]` and seeks the worker to
  `startMs + positionMs`; the pause re-decode (`freshWorker(source, at)`)
  uses the same anchor. Without this, a mid-track seek would land in source
  time outside the window.
- **Duration reporting**: `onOpened` emits `durationChanged` clamped to the
  effective length (and `durationMs()` answers it) — the position slider,
  the manager's gapless arm and MPRIS then all work on the window with no
  manager-side special-casing.
- **Gapless**: `queueNext(item)` answers **false** when the next item has a
  non-zero start (a gated worker may not initial-seek — its drain would
  take the shared ring mid pre-roll). The manager's contract turns that
  into the plain finished path with a gap at that one boundary — the
  designed degradation, no stuck state. (A later refinement could let the
  gated worker decode-from-top-and-discard up to the offset; not needed for
  v1.)
- `RepeatTrack` replays the window for free (a fresh `play` re-applies the
  offset).

### Drivers without the capability

Spotify (provider-owned player) and the null driver keep the default: a
windowed item plays its whole source from the top. It is visible, not
silent — the row's duration column shows the effective length while the
audio runs longer; an optional phase-2 refinement is a manager-side
emulation for end-trims (watch `positionChanged`, advance as if finished at
the window end), which interacts with the gapless arm and is deliberately
out of v1 scope.

## 5. Views, MPRIS, misc

- `MediaListModel` / `MediaGroupModel`: duration column shows
  `effectiveDurationMs()` for windowed items; a windowed row carries a
  tooltip ("plays 03:24–06:10 of the source") — no new glyph in v1.
- MPRIS: report the effective length (it reads `item.durationMs` in two
  places).
- `SingleMetaDataDialog`: start/end are **not** tags (they are identity,
  not metadata) — phase 2 shows them as a read-only line under the source
  row and routes changes through "Split / Trim…", keeping the tag table's
  meaning.
- Pruning is untouched: windowed Plugin/Remote rows are non-local and never
  pruned; an unwindowed local file behaves exactly as today.

## 6. Tests

- `mediaitemstore_test.cpp`: two segments of one source coexist; a third
  insert with a used (source, start, end) is refused; `ensureItem` with a
  window reuses the same segment and creates a sibling for a different one;
  `setWindow` re-keys in place (id stable, playlists keep resolving,
  collision refused); the v2→v3 migration test (hand-crafted v2 db).
- `urlimportdialog_test.cpp`: "Split / Trim…" on a review row replaces it
  with N checked rows (distinct keys, effective durations, default titles);
  the confirmed entries carry the windows and the metadata rides per entry;
  an unwindowed import is byte-identical to today's payload.
- `playlistmanager_test.cpp` / `librarymanager_test.cpp`: the entry-based
  import lands one row per segment in order; a re-import of the same
  segment appends a row but no new item.
- `playbackmanager_test.cpp` (fake player): a windowed item plays with the
  effective duration reported by the driver; the gapless arm fires at the
  window end.
- `plugins/ffmpeg/tests`: `DecodeWorker` with `stopAtMs` on a generated
  file — eos lands at the window, `framesWritten()` covers only it;
  `FFmpegPlayer::play` with `startMs` — position starts at ~0 over the tail
  (the test seam's fake output), duration clamped; `queueNext` refuses a
  windowed item.
- `mpris_test.cpp`: effective length on the property.

## 7. Docs to update (with the change)

- `docs/components.md`: the store's identity is (source, start, end);
  `ensureItem`/`setWindow`; the entry-based import payload and manager
  overloads; the wizard's split/trim stage; the playback-window capability
  and the gapless refusal.
- `docs/persistence.md`: the v3 migration, the two columns, the field list
  count.
- `docs/plugins.md`: the FFmpeg worker's stop-at / initial-offset window
  semantics and the `queueNext` refusal; a tubemusic note (cache shared
  across segments; optional later: `--download-sections` to download only
  the window in "download" mode).

## 8. Phasing

**Phase 1 — the feature end to end:** data model + store keying + v3
migration; `ImportEntry` payload through wizard/sinks/managers; the Split /
Trim dialog and the review-stage menu entry; FFmpeg driver support (offset
start, stop at end, seek anchoring, clamped duration, gapless refusal);
effective duration in views/MPRIS; tests; docs.

**Phase 2 — living with it:** "Split / Trim…" row menus on library and
playlist rows (post-import adjustment via `setWindow`, id-stable); the
read-only window line in the single-item metadata editor; optional
manager-side end-trim emulation for drivers without the capability;
tubemusic `--download-sections`; gated-worker decode-and-discard so
windowed items can gapless into their neighbors.
