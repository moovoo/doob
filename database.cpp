#include "database.h"

#include <QDate>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>

namespace {
int s_connectionCounter = 0;

// The pre-migration backup name: the database's file name plus the
// component, its schema version before the migration and today's date —
// doob.db.items.v2-2025-01-15.bak. A .1, .2, ... suffix keeps a name
// unique when the same state is backed up twice on one day (a failed
// step retried, two components of one file migrating).
QString migrationBackupPath(const QString &path, const QString &component,
                            int version)
{
    const QFileInfo info(path);
    const QString stem = QStringLiteral("%1.%2.v%3-%4")
        .arg(info.fileName(), component, QString::number(version),
             QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd")));
    QString candidate = info.dir().filePath(stem + QStringLiteral(".bak"));
    for (int n = 1; QFile::exists(candidate); ++n)
        candidate = info.dir().filePath(
            stem + '.' + QString::number(n) + QStringLiteral(".bak"));
    return candidate;
}
}

Database::Database()
    : m_connectionName(QStringLiteral("doob_db_%1").arg(++s_connectionCounter))
{
}

Database::~Database()
{
    close();
}

bool Database::open(const QString &path, const QString &component,
                    const QList<DatabaseMigration> &migrations)
{
    close();
    QDir().mkpath(QFileInfo(path).absolutePath());
    // A file that existed before this open may carry data the pending
    // migrations restructure; one created by it is empty and has nothing
    // to lose.
    const bool preExisting = QFileInfo(path).exists();

    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    m_db.setDatabaseName(path);
    if (!m_db.open()) {
        qWarning("Database: %s on %s: cannot open: %s",
                 qPrintable(component), qPrintable(path),
                 qPrintable(m_db.lastError().text()));
        close();
        return false;
    }

    // The version is recorded per component (one row each), so several
    // components may share one file. A missing table or row is version 0.
    const QStringList schemaVersionStatements = {
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS schema_version ("
            "component TEXT NOT NULL PRIMARY KEY, "
            "version INTEGER NOT NULL)"),
    };
    if (!execStatements(m_db, schemaVersionStatements)) {
        close();
        return false;
    }

    const int version = readRecordedVersion(m_db, component);

    bool migrating = false;
    for (const DatabaseMigration &migration : migrations)
        migrating |= migration.version > version;
    if (migrating && preExisting) {
        // One snapshot of the whole file per component migration, before
        // the first step: a failed or wrong step can be restored from it.
        const QString backup = migrationBackupPath(path, component, version);
        if (!QFile::copy(path, backup)) {
            qWarning("Database: %s on %s: cannot back up the v%d state to %s "
                     "before migrating",
                     qPrintable(component), qPrintable(path), version,
                     qPrintable(backup));
            close();
            return false;
        }
        // The console line names the file a support report should grab.
        qInfo("Database: %s on %s: backed up the pre-migration (v%d) state "
              "to %s",
              qPrintable(component), qPrintable(path), version,
              qPrintable(backup));
    }

    const int finalVersion =
        applyPendingMigrations(path, component, version, migrations);
    if (finalVersion < 0) {
        close();
        return false;
    }
    m_schemaVersion = finalVersion;
    return true;
}

int Database::readRecordedVersion(QSqlDatabase &db, const QString &component)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT version FROM schema_version WHERE component = ?"));
    q.bindValue(0, component);
    if (q.exec() && q.next())
        return q.value(0).toInt();
    return 0;
}

int Database::applyPendingMigrations(const QString &path, const QString &component,
                                     int startVersion,
                                     const QList<DatabaseMigration> &migrations)
{
    // The steps are applied one by one in version order, each in its own
    // transaction together with the version bump: a failed step rolls back
    // completely (the database stays at the previous version) and is
    // retried on the next open. Every outcome is logged with the component,
    // the file and the from/to versions, so a console fragment shows
    // exactly how far a migration got.
    int version = startVersion;
    bool applied = false;
    for (const DatabaseMigration &migration : migrations) {
        if (migration.version <= version)
            continue;

        if (!m_db.transaction()) {
            qWarning("Database: %s on %s: cannot begin migration v%d -> v%d",
                     qPrintable(component), qPrintable(path), version,
                     migration.version);
            return -1;
        }

        // The error text travels with the failing query — this Qt build
        // never puts query errors into QSqlDatabase::lastError(). A failed
        // step reported its statement already (execStatements); the phase
        // line below says where in the transaction it stopped.
        bool ok = migration.apply(m_db);
        QString phase = QStringLiteral("applying the step");
        QString error;
        if (ok) {
            QSqlQuery bump(m_db);
            bump.prepare(QStringLiteral(
                "INSERT INTO schema_version (component, version) VALUES (?, ?) "
                "ON CONFLICT (component) "
                "DO UPDATE SET version = excluded.version"));
            bump.bindValue(0, component);
            bump.bindValue(1, migration.version);
            if (!bump.exec()) {
                ok = false;
                phase = QStringLiteral("recording the new version");
                error = bump.lastError().text();
            }
        }
        if (ok && !m_db.commit()) {
            ok = false;
            phase = QStringLiteral("committing");
        }
        if (!ok) {
            m_db.rollback();
            const QString tail =
                error.isEmpty() ? QString() : QStringLiteral(": ") + error;
            qWarning("Database: %s on %s: migration v%d -> v%d failed while %s%s",
                     qPrintable(component), qPrintable(path), version,
                     migration.version, qPrintable(phase), qPrintable(tail));
            return -1;
        }
        qInfo("Database: %s on %s: applied migration to v%d",
              qPrintable(component), qPrintable(path), migration.version);
        version = migration.version;
        applied = true;
    }

    if (!applied)
        qInfo("Database: %s on %s: schema at v%d, no migration needed",
              qPrintable(component), qPrintable(path), version);
    return version;
}

bool Database::execStatements(QSqlDatabase &db, const QStringList &statements)
{
    for (const QString &statement : statements) {
        QSqlQuery q(db);
        if (!q.exec(statement)) {
            // The statement is the migration's own DDL: it says which one
            // of the step's statements failed.
            qWarning("Database: statement failed: %s: %s",
                     qPrintable(statement), qPrintable(q.lastError().text()));
            return false;
        }
    }
    return true;
}

bool Database::inTransaction(QSqlDatabase db,
                             const std::function<bool(QSqlDatabase &)> &apply,
                             const QString &what)
{
    if (!db.transaction()) {
        qWarning("%s: cannot begin transaction: %s",
                 qPrintable(what), qPrintable(db.lastError().text()));
        return false;
    }
    const bool ok = apply(db);
    if (!ok) {
        db.rollback();
        return false;  // the lambda reported what failed
    }
    if (!db.commit()) {
        qWarning("%s: cannot commit transaction: %s",
                 qPrintable(what), qPrintable(db.lastError().text()));
        db.rollback();
        return false;
    }
    return true;
}

QString Database::nonNull(const QString &s)
{
    return s.isNull() ? QStringLiteral("") : s;
}

QStringList Database::tableColumns(const QSqlDatabase &db, const QString &table)
{
    QStringList columns;
    QSqlQuery q(db);
    if (q.exec(QStringLiteral("PRAGMA table_info(") + table + ')')) {
        while (q.next())
            columns << q.value(1).toString();
    }
    return columns;
}

void Database::close()
{
    if (!m_db.isValid())
        return;
    if (m_db.isOpen())
        m_db.close();
    m_db = QSqlDatabase();
    QSqlDatabase::removeDatabase(m_connectionName);
    m_schemaVersion = 0;
}

bool Database::isOpen() const
{
    return m_db.isValid() && m_db.isOpen();
}

int Database::schemaVersion() const
{
    return m_schemaVersion;
}
