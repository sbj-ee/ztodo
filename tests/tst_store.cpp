// Storage: per-device op logs in a shared folder, merged last-writer-wins.
// Two Store instances on one folder stand in for two devices syncing via Box.
#include "Settings.hpp"
#include "Store.hpp"
#include "UndoStack.hpp"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <limits>

using namespace ztodo;

class TstStore : public QObject {
    Q_OBJECT

private:
    static Task simple(const QString &title)
    {
        Task t;
        t.title = title;
        return t;
    }
    // One log line, as a device would write it (no raw strings: moc in Qt 6.4
    // mis-parses them).
    static QByteArray line(qint64 ts, const QString &dev, const QString &kind, const QString &id, const QString &title)
    {
        Op op;
        op.ts = ts;
        op.device = dev;
        op.kind = kind;
        op.id = id;
        op.fields.insert("title", title);
        return op.toJsonLine();
    }
    static QByteArray readAll(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }

private slots:
    void createsLayout()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path() + "/data", "laptop-1"));
        QVERIFY(QFileInfo::exists(tmp.path() + "/data/ztodo.json"));
        QVERIFY(QFileInfo(tmp.path() + "/data/devices").isDir());
        QVERIFY(!s.addTask(simple("Buy milk")).isEmpty());
        QVERIFY(QFileInfo::exists(tmp.path() + "/data/devices/laptop-1.jsonl"));
    }

    void rejectsBadDeviceId()
    {
        QTemporaryDir tmp;
        Store s;
        QString err;
        QVERIFY(!s.open(tmp.path(), "../evil", &err));
        QVERIFY(!err.isEmpty());
    }

    void refusesNewerFormat()
    {
        QTemporaryDir tmp;
        QFile f(tmp.path() + "/ztodo.json");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{\"format\":\"ztodo\",\"version\":2}");
        f.close();
        Store s;
        QString err;
        QVERIFY(!s.open(tmp.path(), "a", &err));
        QVERIFY(err.contains("newer"));
    }

    void persistsAcrossReopen()
    {
        QTemporaryDir tmp;
        QString id;
        {
            Store s;
            QVERIFY(s.open(tmp.path(), "dev-a"));
            Task t = simple("Write report");
            t.priority = 1;
            t.dueDate = QDate(2026, 11, 20);
            t.dueTime = QTime(17, 0);
            t.labels = {"l1"};
            t.recur = "every week";
            id = s.addTask(t);
        }
        Store s;
        QVERIFY(s.open(tmp.path(), "dev-a"));
        Task t;
        QVERIFY(s.task(id, &t));
        QCOMPARE(t.title, QString("Write report"));
        QCOMPARE(t.priority, 1);
        QCOMPARE(t.dueDate, QDate(2026, 11, 20));
        QCOMPARE(t.dueTime, QTime(17, 0));
        QCOMPARE(t.labels, QStringList{"l1"});
        QCOMPARE(t.recur, QString("every week"));
    }

    void twoDevicesMerge()
    {
        QTemporaryDir tmp;
        Store a;
        Store b;
        QVERIFY(a.open(tmp.path(), "dev-a"));
        QVERIFY(b.open(tmp.path(), "dev-b"));
        const QString id = a.addTask(simple("Shared"));
        QVERIFY(b.reload());
        Task t;
        QVERIFY(b.task(id, &t));
        QCOMPARE(t.title, QString("Shared"));
        // Each device writes only its own file.
        QCOMPARE(Store::logFileCount(tmp.path()), 1);
        QVERIFY(b.setTaskFields(id, {{"notes", "from b"}}));
        QCOMPARE(Store::logFileCount(tmp.path()), 2);
        QVERIFY(a.reload());
        QVERIFY(a.task(id, &t));
        QCOMPARE(t.notes, QString("from b"));
    }

    void lastWriterWinsPerField()
    {
        QTemporaryDir tmp;
        Store a;
        Store b;
        qint64 clockA = 1000;
        qint64 clockB = 1000;
        a.setClockForTests([&] { return clockA; });
        b.setClockForTests([&] { return clockB; });
        QVERIFY(a.open(tmp.path(), "dev-a"));
        QVERIFY(b.open(tmp.path(), "dev-b"));
        const QString id = a.addTask(simple("Original"));
        b.reload();
        // Offline edits on both devices: different fields both survive; the
        // same field goes to the later write.
        clockA = 5000;
        clockB = 6000;
        QVERIFY(a.setTaskFields(id, {{"title", "A title"}, {"priority", 2}}));
        QVERIFY(b.setTaskFields(id, {{"title", "B title"}, {"notes", "B notes"}}));
        a.reload();
        b.reload();
        Task ta;
        Task tb;
        QVERIFY(a.task(id, &ta));
        QVERIFY(b.task(id, &tb));
        QCOMPARE(ta.title, QString("B title"));
        QCOMPARE(ta.priority, 2);
        QCOMPARE(ta.notes, QString("B notes"));
        QCOMPARE(tb.title, ta.title);
        QCOMPARE(tb.priority, ta.priority);
        QCOMPARE(tb.notes, ta.notes);
    }

    void clockNeverGoesBackwards()
    {
        // A device whose wall clock is behind still overrides what it has seen.
        QTemporaryDir tmp;
        Store a;
        Store b;
        a.setClockForTests([] { return qint64(900000); });
        b.setClockForTests([] { return qint64(100); }); // far behind
        QVERIFY(a.open(tmp.path(), "dev-a"));
        QVERIFY(b.open(tmp.path(), "dev-b"));
        const QString id = a.addTask(simple("x"));
        b.reload();
        QVERIFY(b.setTaskFields(id, {{"title", "edited on b"}}));
        a.reload();
        Task t;
        QVERIFY(a.task(id, &t));
        QCOMPARE(t.title, QString("edited on b"));
    }

    // One far-future line in the shared folder (found by fuzz_oplog) used to
    // pull every device's clock to it; at INT64_MAX the next tick()
    // overflowed and every later write was invalid. Now: an out-of-range ts
    // is skipped, and a far-future one wins its own field but doesn't move
    // the clock, so other edits keep working.
    void farFutureLineDoesNotPoisonTheClock()
    {
        QTemporaryDir tmp;
        QVERIFY(QDir(tmp.path()).mkpath("devices"));
        QFile evil(tmp.path() + "/devices/evil.jsonl");
        QVERIFY(evil.open(QIODevice::WriteOnly));
        evil.write(line(std::numeric_limits<qint64>::max(), "evil", "task", "t1", "end of time"));
        evil.write(line((qint64(1) << 53) - 1, "evil", "task", "t2", "far future"));
        evil.close();

        Store a;
        a.setClockForTests([] { return qint64(1'800'000'000'000); });
        QVERIFY(a.open(tmp.path(), "dev-a"));
        Task t;
        QVERIFY(!a.task("t1", &t)); // out of range: skipped
        QVERIFY(a.task("t2", &t));
        QCOMPARE(t.title, QString("far future")); // merged as usual

        const QString id = a.addTask(simple("still works"));
        QVERIFY(!id.isEmpty());
        QVERIFY(a.setTaskFields(id, {{"title", "edited"}}));
        Store b;
        QVERIFY(b.open(tmp.path(), "dev-b"));
        QVERIFY(b.task(id, &t));
        QCOMPARE(t.title, QString("edited"));
        const QByteArray log = readAll(a.ownLogPath());
        QVERIFY(!log.contains("9007199254740"));
    }

    void tieBreaksOnDeviceId()
    {
        QTemporaryDir tmp;
        Store a;
        Store b;
        a.setClockForTests([] { return qint64(5000); });
        b.setClockForTests([] { return qint64(5000); });
        QVERIFY(a.open(tmp.path(), "dev-a"));
        QVERIFY(b.open(tmp.path(), "dev-b"));
        QVERIFY(a.put("task", "t1", {{"title", "from a"}}));
        QVERIFY(b.put("task", "t1", {{"title", "from b"}}));
        a.reload();
        b.reload();
        Task ta;
        Task tb;
        QVERIFY(a.task("t1", &ta));
        QVERIFY(b.task("t1", &tb));
        QCOMPARE(ta.title, tb.title); // same answer on both devices
        QCOMPARE(ta.title, QString("from b"));
    }

    void ignoresTornAndGarbageLines()
    {
        QTemporaryDir tmp;
        QDir().mkpath(tmp.path() + "/devices");
        QFile f(tmp.path() + "/devices/other-1.jsonl");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("not json\n");
        f.write(line(10, "other-1", "task", "t1", "ok"));
        f.write(line(11, "other-1", "task", "t2", "bad kind").replace("\"task\"", "\"bogus\""));
        const QByteArray full = line(12, "other-1", "task", "t1", "torn fixed");
        const qsizetype cut = full.indexOf(" fixed");
        f.write(full.left(cut)); // no newline yet
        f.close();
        Store s;
        QVERIFY(s.open(tmp.path(), "me"));
        QCOMPARE(s.tasks().size(), 1);
        QCOMPARE(s.tasks().first().title, QString("ok"));
        // The rest of the line arrives (sync finished).
        QVERIFY(f.open(QIODevice::Append));
        f.write(full.mid(cut));
        f.close();
        QTest::qWait(20); // mtime granularity
        QVERIFY(f.open(QIODevice::Append));
        QVERIFY(f.setFileTime(QDateTime::currentDateTime().addSecs(5), QFileDevice::FileModificationTime));
        f.close();
        QVERIFY(s.reload());
        QCOMPARE(s.tasks().first().title, QString("torn fixed"));
    }

    void ownTornLineIsTerminated()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "me"));
        QFile f(s.ownLogPath());
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(line(1, "me", "task", "x", "lost").left(30)); // crash mid-write
        f.close();
        const QString id = s.addTask(simple("after crash"));
        Store other;
        QVERIFY(other.open(tmp.path(), "other"));
        Task t;
        QVERIFY(other.task(id, &t));
    }

    void readsConflictCopies()
    {
        // rclone bisync renames a conflicting file to *.jsonl.conflict1; the
        // ops in it must still count.
        QTemporaryDir tmp;
        QDir().mkpath(tmp.path() + "/devices");
        QFile f(tmp.path() + "/devices/x-1.jsonl.conflict1");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(line(10, "x-1", "task", "t9", "from conflict copy"));
        f.close();
        Store s;
        QVERIFY(s.open(tmp.path(), "me"));
        QCOMPARE(s.tasks().size(), 1);
    }

    void deleteHidesTaskAndSubtasks()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "me"));
        const QString parent = s.addTask(simple("parent"));
        Task child = simple("child");
        child.parent = parent;
        s.addTask(child);
        QCOMPARE(s.tasks().size(), 2);
        QVERIFY(s.remove("task", parent));
        QCOMPARE(s.tasks().size(), 0);
    }

    // Device A deletes a project while device B, offline, files a new task
    // under it. After merging, the task must not vanish from every list: it
    // reads as an Inbox task, and goes back to the project if that is restored.
    void taskInDeletedProjectFallsBackToInbox()
    {
        QTemporaryDir tmp;
        Store a;
        Store b;
        QVERIFY(a.open(tmp.path(), "dev-a"));
        QVERIFY(b.open(tmp.path(), "dev-b"));
        const QString pid = a.addProject("Work");
        QVERIFY(b.reload());
        QVERIFY(a.remove("project", pid));
        Task t = simple("filed offline");
        t.project = pid;
        const QString id = b.addTask(t); // b has not seen the delete yet
        QVERIFY(a.reload());
        QVERIFY(b.reload());
        for (Store *s : {&a, &b}) {
            Task got;
            QVERIFY(s->task(id, &got));
            QCOMPARE(got.project, QString());
            QCOMPARE(s->tasks().size(), 1);
            QCOMPARE(s->tasks().first().project, QString());
        }
        QVERIFY(a.put("project", pid, {{"deleted", false}}));
        Task got;
        QVERIFY(a.task(id, &got));
        QCOMPARE(got.project, pid);
        QCOMPARE(a.tasks().first().project, pid);
    }

    void completeAndUndo()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "me"));
        const QString id = s.addTask(simple("once"));
        const QJsonObject before = s.complete(id);
        Task t;
        QVERIFY(s.task(id, &t));
        QVERIFY(t.done);
        QVERIFY(t.doneAt.isValid());
        QVERIFY(s.setTaskFields(id, before)); // undo
        QVERIFY(s.task(id, &t));
        QVERIFY(!t.done);
    }

    void completeRecurringMovesDate()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "me"));
        Task t = simple("Water plants");
        t.dueDate = QDate(2026, 11, 12);
        t.recur = "every 3 days";
        const QString id = s.addTask(t);
        s.complete(id, QDate(2026, 11, 12));
        QVERIFY(s.task(id, &t));
        QVERIFY(!t.done);
        QCOMPARE(t.dueDate, QDate(2026, 11, 15));
    }

    // A monthly task on the 31st goes back to the 31st after a short month,
    // undo puts the anchor back, and setting the date by hand resets it.
    void completeMonthlyKeepsDayOfMonth()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "me"));
        Task t = simple("Pay card");
        t.dueDate = QDate(2027, 1, 31);
        t.recur = "every month";
        const QString id = s.addTask(t);
        s.complete(id, QDate(2027, 1, 31));
        QVERIFY(s.task(id, &t));
        QCOMPARE(t.dueDate, QDate(2027, 2, 28));
        const QJsonObject before = s.complete(id, QDate(2027, 2, 28));
        QVERIFY(s.task(id, &t));
        QCOMPARE(t.dueDate, QDate(2027, 3, 31));
        QVERIFY(s.put("task", id, before)); // undo
        QVERIFY(s.task(id, &t));
        QCOMPARE(t.dueDate, QDate(2027, 2, 28));
        s.complete(id, QDate(2027, 2, 28));
        QVERIFY(s.task(id, &t));
        QCOMPARE(t.dueDate, QDate(2027, 3, 31));

        // Moved to Apr 30 by hand: it now repeats on the 30th.
        QVERIFY(s.setTaskFields(id, {{"due", "2027-04-30"}}));
        s.complete(id, QDate(2027, 4, 30));
        QVERIFY(s.task(id, &t));
        QCOMPARE(t.dueDate, QDate(2027, 5, 30));

        // A log from before 1.0.1 (no anchor) still works: the date's own day.
        QVERIFY(s.put("task", id, {{"due", "2027-06-28"}, {"anchor", QJsonValue()}}));
        s.complete(id, QDate(2027, 6, 28));
        QVERIFY(s.task(id, &t));
        QCOMPARE(t.dueDate, QDate(2027, 7, 28));
    }

    void completionRecords()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "me"));
        const QString p = s.addProject("Work");
        Task once = simple("once");
        once.project = p;
        const QString id = s.addTask(once);

        QList<FieldRestore> undo;
        const QJsonObject before = s.complete(id, QDate::currentDate(), &undo);
        QCOMPARE(s.completions().size(), 1);
        const Completion c = s.completions().first();
        QCOMPARE(c.task, id);
        QCOMPARE(c.project, p);
        Task t;
        QVERIFY(s.task(id, &t));
        QCOMPARE(c.at, t.doneAt); // same instant, so history doesn't count it twice
        QCOMPARE(undo.size(), 1);

        // Undo: the record goes with the completion.
        s.beginBatch();
        QVERIFY(s.setTaskFields(id, before));
        QVERIFY(s.put(undo.first().kind, undo.first().id, undo.first().before));
        s.endBatch();
        QVERIFY(s.completions().isEmpty());

        // Complete, then reopen: the reopen removes the record, and undoing
        // the reopen brings it back.
        s.complete(id);
        QCOMPARE(s.completions().size(), 1);
        undo.clear();
        const QJsonObject reopenBefore = s.complete(id, QDate::currentDate(), &undo);
        QVERIFY(s.completions().isEmpty());
        QCOMPARE(undo.size(), 1);
        QVERIFY(s.setTaskFields(id, reopenBefore));
        QVERIFY(s.put(undo.first().kind, undo.first().id, undo.first().before));
        QCOMPARE(s.completions().size(), 1);

        // A recurring task gets one record per completion.
        Task r = simple("Water plants");
        r.dueDate = QDate(2026, 11, 12);
        r.recur = "every day";
        const QString rid = s.addTask(r);
        s.complete(rid, QDate(2026, 11, 12));
        s.complete(rid, QDate(2026, 11, 13));
        int n = 0;
        for (const Completion &x : s.completions()) {
            n += x.task == rid ? 1 : 0;
        }
        QCOMPARE(n, 2);

        // Records sync like everything else, and survive compaction.
        Store other;
        QVERIFY(other.open(tmp.path(), "other"));
        QCOMPARE(other.completions().size(), 3);
        s.compactOwnLog();
        Store again;
        QVERIFY(again.open(tmp.path(), "again"));
        QCOMPARE(again.completions().size(), 3);
        // Not tasks, projects or labels.
        QCOMPARE(again.tasks().size(), 2);
        QCOMPARE(again.labels().size(), 0);
    }


    static int recordsFor(const Store &s, const QString &id)
    {
        int n = 0;
        for (const Completion &c : s.completions()) {
            n += c.task == id ? 1 : 0;
        }
        return n;
    }
    // Undo one complete()/reopen as MainWindow does: the task fields and the
    // completion record.
    static void undoComplete(Store &s, const QString &id, const QJsonObject &before, const QList<FieldRestore> &records)
    {
        s.beginBatch();
        s.setTaskFields(id, before);
        for (const FieldRestore &r : records) {
            s.put(r.kind, r.id, r.before);
        }
        s.endBatch();
    }

    void countLimitedProgressionAndUndo()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "me"));
        Task t = simple("morning checks");
        t.dueDate = QDate(2026, 11, 16);
        t.recur = "every day";
        t.recurLimit = 3;
        const QString id = s.addTask(t);
        QVERIFY(s.task(id, &t));
        QCOMPARE(t.recurLimit, 3);
        QCOMPARE(t.recurDone, 0);
        QCOMPARE(t.occurrenceProgress(), QString("1/3"));

        // 1/3 -> 2/3
        QList<FieldRestore> rec;
        QJsonObject before = s.complete(id, QDate(2026, 11, 16), &rec);
        QVERIFY(s.task(id, &t));
        QVERIFY(!t.done);
        QCOMPARE(t.recurDone, 1);
        QCOMPARE(t.dueDate, QDate(2026, 11, 17));
        QCOMPARE(t.occurrenceProgress(), QString("2/3"));
        QCOMPARE(recordsFor(s, id), 1);

        // Undo the intermediate completion: back to 1/3 on the 16th.
        undoComplete(s, id, before, rec);
        QVERIFY(s.task(id, &t));
        QVERIFY(!t.done);
        QCOMPARE(t.recurDone, 0);
        QCOMPARE(t.dueDate, QDate(2026, 11, 16));
        QCOMPARE(t.occurrenceProgress(), QString("1/3"));
        QCOMPARE(recordsFor(s, id), 0);

        s.complete(id, QDate(2026, 11, 16));
        // 2/3 -> 3/3
        s.complete(id, QDate(2026, 11, 17));
        QVERIFY(s.task(id, &t));
        QVERIFY(!t.done);
        QCOMPARE(t.occurrenceProgress(), QString("3/3"));
        QCOMPARE(t.dueDate, QDate(2026, 11, 18));

        // 3/3: the last occurrence completes the task and keeps its date.
        rec.clear();
        before = s.complete(id, QDate(2026, 11, 18), &rec);
        QVERIFY(s.task(id, &t));
        QVERIFY(t.done);
        QCOMPARE(t.recurDone, 3);
        QCOMPARE(t.dueDate, QDate(2026, 11, 18));
        QCOMPARE(t.occurrenceProgress(), QString("3/3"));
        QCOMPARE(recordsFor(s, id), 3); // every occurrence counts

        // Undo the final occurrence: open again, on 3/3.
        undoComplete(s, id, before, rec);
        QVERIFY(s.task(id, &t));
        QVERIFY(!t.done);
        QCOMPARE(t.recurDone, 2);
        QCOMPARE(t.dueDate, QDate(2026, 11, 18));
        QCOMPARE(t.occurrenceProgress(), QString("3/3"));
        QCOMPARE(recordsFor(s, id), 2);

        // Finish again, then reopen: back on the last occurrence, and the
        // last record no longer counts (as for any reopened task).
        s.complete(id, QDate(2026, 11, 18));
        QVERIFY(s.task(id, &t));
        QVERIFY(t.done);
        rec.clear();
        const QJsonObject reopenBefore = s.complete(id, QDate(2026, 11, 19), &rec);
        QVERIFY(s.task(id, &t));
        QVERIFY(!t.done);
        QCOMPARE(t.recurDone, 2);
        QCOMPARE(t.occurrenceProgress(), QString("3/3"));
        QCOMPARE(recordsFor(s, id), 2);
        undoComplete(s, id, reopenBefore, rec); // undo the reopen
        QVERIFY(s.task(id, &t));
        QVERIFY(t.done);
        QCOMPARE(t.recurDone, 3);
        QCOMPARE(recordsFor(s, id), 3);

        // Reopened, completing it finishes it again.
        s.complete(id);
        s.complete(id, QDate(2026, 11, 19));
        QVERIFY(s.task(id, &t));
        QVERIFY(t.done);
        QCOMPARE(recordsFor(s, id), 3);
    }

    void countLimitedOnceAndUnlimitedUnaffected()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "me"));
        Task t = simple("once");
        t.dueDate = QDate(2026, 11, 16);
        t.recur = "every week";
        t.recurLimit = 1;
        const QString id = s.addTask(t);
        QList<FieldRestore> rec;
        const QJsonObject before = s.complete(id, QDate(2026, 11, 16), &rec);
        QVERIFY(s.task(id, &t));
        QVERIFY(t.done);
        QCOMPARE(t.recurDone, 1);
        undoComplete(s, id, before, rec);
        QVERIFY(s.task(id, &t));
        QVERIFY(!t.done);
        QCOMPARE(t.recurDone, 0);
        QCOMPARE(t.occurrenceProgress(), QString("1/1"));

        // No limit: never done, no count written.
        Task u = simple("unlimited");
        u.dueDate = QDate(2026, 11, 16);
        u.recur = "every day";
        const QString uid = s.addTask(u);
        for (int i = 0; i < 5; ++i) {
            s.complete(uid, QDate(2026, 11, 16).addDays(i));
        }
        QVERIFY(s.task(uid, &u));
        QVERIFY(!u.done);
        QCOMPARE(u.dueDate, QDate(2026, 11, 21));
        QVERIFY(u.occurrenceProgress().isEmpty());
        for (const QByteArray &l : readAll(s.ownLogPath()).split('\n')) {
            if (l.contains(uid.toUtf8())) {
                QVERIFY(!l.contains("recurLimit"));
                QVERIFY(!l.contains("recurDone"));
            }
        }
    }

    // Logs from before 1.1.0 have no limit fields; unknown fields on a task
    // are kept through merge and compaction.
    void countLimitSyncCompatibility()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "me"));
        const QString dir = tmp.path() + "/devices/";
        auto append = [](const QString &path, const QByteArray &bytes) {
            QFile f(path);
            QVERIFY(f.open(QIODevice::Append));
            f.write(bytes);
        };
        // An older device's task, and a line with fields it doesn't know.
        append(dir + "old-00000001.jsonl",
               "{\"ts\":1000,\"dev\":\"old-00000001\",\"k\":\"task\",\"id\":\"old1\",\"f\":{\"title\":\"Water plants\",\"due\":\"2026-11-16\",\"recur\":\"every day\",\"done\":false}}\n"
               "{\"ts\":1001,\"dev\":\"old-00000001\",\"k\":\"task\",\"id\":\"new1\",\"f\":{\"title\":\"morning checks\",\"due\":\"2026-11-16\",\"recur\":\"every day\",\"recurLimit\":7,\"recurDone\":1,\"done\":false}}\n");
        QVERIFY(s.reload());
        Task t;
        QVERIFY(s.task("old1", &t));
        QCOMPARE(t.recurLimit, 0);
        QVERIFY(t.occurrenceProgress().isEmpty());
        s.complete("old1", QDate(2026, 11, 16));
        QVERIFY(s.task("old1", &t));
        QVERIFY(!t.done);
        QCOMPARE(t.dueDate, QDate(2026, 11, 17));

        QVERIFY(s.task("new1", &t));
        QCOMPARE(t.recurLimit, 7);
        QCOMPARE(t.occurrenceProgress(), QString("2/7"));

        // Round trip through another device reading the folder.
        Task n = simple("Report");
        n.recur = "every week";
        n.recurLimit = 4;
        n.recurDone = 2;
        const QString nid = s.addTask(n);
        Store other;
        QVERIFY(other.open(tmp.path(), "other"));
        QVERIFY(other.task(nid, &t));
        QCOMPARE(t.recurLimit, 4);
        QCOMPARE(t.recurDone, 2);
        QCOMPARE(t.occurrenceProgress(), QString("3/4"));

        // An older device completes it without knowing the count: it moves on
        // and the count stays; a later completion here counts from there.
        append(dir + "old-00000001.jsonl",
               "{\"ts\":99999999999999,\"dev\":\"old-00000001\",\"k\":\"task\",\"id\":\"" + nid.toUtf8()
                   + "\",\"f\":{\"due\":\"2026-11-30\"}}\n");
        QVERIFY(s.reload());
        QVERIFY(s.task(nid, &t));
        QCOMPARE(t.recurDone, 2);

        // Compaction keeps the limit fields.
        s.compactOwnLog();
        Store again;
        QVERIFY(again.open(tmp.path(), "again"));
        QVERIFY(again.task(nid, &t));
        QCOMPARE(t.recurLimit, 4);
        QCOMPARE(t.recurDone, 2);

        // Out-of-range or odd values are clamped, and a limit on a task that
        // doesn't repeat is ignored.
        QVERIFY(s.setTaskFields(nid, {{"recurLimit", -3}}));
        QVERIFY(s.task(nid, &t));
        QCOMPARE(t.recurLimit, 0);
        QVERIFY(s.setTaskFields(nid, {{"recurLimit", "seven"}}));
        QVERIFY(s.task(nid, &t));
        QCOMPARE(t.recurLimit, 0);
        QVERIFY(s.setTaskFields("old1", {{"recur", ""}, {"recurLimit", 5}}));
        QVERIFY(s.task("old1", &t));
        QCOMPARE(t.recurLimit, 0);
    }

    // Two devices change the limit and the count independently: each field
    // keeps its latest write.
    void countLimitMergePerField()
    {
        QTemporaryDir tmp;
        Store a;
        Store b;
        QVERIFY(a.open(tmp.path(), "dev-a"));
        QVERIFY(b.open(tmp.path(), "dev-b"));
        Task t = simple("morning checks");
        t.dueDate = QDate(2026, 11, 16);
        t.recur = "every day";
        t.recurLimit = 7;
        const QString id = a.addTask(t);
        QVERIFY(b.reload());
        b.complete(id, QDate(2026, 11, 16)); // dev-b: recurDone 1
        QVERIFY(a.reload());
        QVERIFY(a.setTaskFields(id, {{"recurLimit", 5}})); // dev-a: limit 5
        QVERIFY(b.reload());
        QVERIFY(b.task(id, &t));
        QCOMPARE(t.recurLimit, 5);
        QCOMPARE(t.recurDone, 1);
        QCOMPARE(t.occurrenceProgress(), QString("2/5"));
        QVERIFY(a.task(id, &t));
        QCOMPARE(t.recurLimit, 5);
        QCOMPARE(t.recurDone, 1);
    }

    void unknownKindsAreSkipped()
    {
        // What a 0.4.x device does with a completion line is what this
        // version does with any kind it doesn't know: skip the line.
        Op op;
        QVERIFY(!Op::fromJsonLine(R"({"ts":1,"dev":"d","k":"widget","id":"x","f":{}})", &op));
        QVERIFY(Op::fromJsonLine(R"({"ts":1,"dev":"d","k":"completion","id":"x","f":{}})", &op));
    }

    void findByName()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "me"));
        const QString p = s.addProject("Home Improvement");
        QCOMPARE(s.findProject("home_improvement"), p);
        QCOMPARE(s.findProject("HomeImprovement"), p);
        QVERIFY(s.findProject("garden").isEmpty());
        const QString l = s.addLabel("errand");
        QCOMPARE(s.findLabel("Errand"), l);
        QCOMPARE(s.projects().size(), 1);
        s.remove("project", p);
        QCOMPARE(s.projects().size(), 0);
    }

    // Two devices offline both quick-add "#Work" (and "@home"/"@Home"): two
    // projects with the same name and order. Every device must list them in
    // the same order and resolve the name to the same one (the lower id),
    // or later tasks are filed under different projects on each device.
    void sameNameResolvesTheSameEverywhere()
    {
        QTemporaryDir tmp;
        Store a;
        Store b;
        QVERIFY(a.open(tmp.path(), "dev-a"));
        QVERIFY(b.open(tmp.path(), "dev-b"));
        const QString pa = a.addProject("Work");
        const QString pb = b.addProject("Work");
        const QString la = a.addLabel("home");
        const QString lb = b.addLabel("Home");
        a.reload();
        b.reload();
        QCOMPARE(a.projects().size(), 2);
        QCOMPARE(a.projects().at(0).order, a.projects().at(1).order);
        QCOMPARE(a.projects().at(0).id, std::min(pa, pb));
        QCOMPARE(b.projects().at(0).id, std::min(pa, pb));
        QCOMPARE(a.findProject("work"), std::min(pa, pb));
        QCOMPARE(b.findProject("work"), std::min(pa, pb));
        QCOMPARE(a.labels().at(0).id, std::min(la, lb));
        QCOMPARE(b.labels().at(0).id, std::min(la, lb));
        QCOMPARE(a.findLabel("HOME"), std::min(la, lb));
        QCOMPARE(b.findLabel("HOME"), std::min(la, lb));
    }

    void compactionKeepsState()
    {
        QTemporaryDir tmp;
        Store a;
        Store b;
        QVERIFY(a.open(tmp.path(), "dev-a"));
        QVERIFY(b.open(tmp.path(), "dev-b"));
        const QString id = a.addTask(simple("v0"));
        for (int i = 1; i <= 50; ++i) {
            a.setTaskFields(id, {{"title", QString("v%1").arg(i)}});
        }
        b.reload();
        b.setTaskFields(id, {{"notes", "b"}});
        a.reload();
        const qint64 before = QFileInfo(a.ownLogPath()).size();
        QVERIFY(a.compactOwnLog() > 0);
        QVERIFY(QFileInfo(a.ownLogPath()).size() < before);
        // A fresh reader sees the same thing.
        Store c;
        QVERIFY(c.open(tmp.path(), "dev-c"));
        Task t;
        QVERIFY(c.task(id, &t));
        QCOMPARE(t.title, QString("v50"));
        QCOMPARE(t.notes, QString("b"));
        QCOMPARE(t.priority, 4);
    }

    // The periodic compaction (app/main.cpp) only rewrites a log past the
    // threshold, and keeps the state.
    void compactsOnlyOverThreshold()
    {
        QTemporaryDir tmp;
        Store a;
        QVERIFY(a.open(tmp.path(), "dev-a"));
        const QString id = a.addTask(simple("v0"));
        for (int i = 1; i <= 50; ++i) {
            a.setTaskFields(id, {{"title", QString("v%1").arg(i)}});
        }
        const qint64 size = QFileInfo(a.ownLogPath()).size();
        QCOMPARE(a.compactOwnLogIfOver(size), qint64(0)); // not over: untouched
        QCOMPARE(QFileInfo(a.ownLogPath()).size(), size);
        QVERIFY(a.compactOwnLogIfOver(size - 1) > 0);
        QVERIFY(QFileInfo(a.ownLogPath()).size() < size);
        Task t;
        QVERIFY(a.task(id, &t));
        QCOMPARE(t.title, QString("v50"));
        Store closed;
        QCOMPARE(closed.compactOwnLogIfOver(0), qint64(0));
    }

    void incrementalReadPicksUpAppendsAndRewrites()
    {
        QTemporaryDir tmp;
        Store a, b;
        QVERIFY(a.open(tmp.path(), "dev-a"));
        QVERIFY(b.open(tmp.path(), "dev-b"));
        const QString t1 = a.addTask(simple("one"));
        QVERIFY(b.reload());
        QCOMPARE(b.tasks().size(), 1);
        // Appended lines only.
        const QString t2 = a.addTask(simple("two"));
        QVERIFY(b.reload());
        QCOMPARE(b.tasks().size(), 2);
        // A rewritten (compacted) log of a different shape: still converges.
        a.setTaskFields(t1, QJsonObject{{"title", "one!"}});
        a.setTaskFields(t1, QJsonObject{{"title", "one!!"}});
        a.compactOwnLog();
        a.setTaskFields(t2, QJsonObject{{"title", "two!"}});
        QVERIFY(b.reload());
        Task t;
        QVERIFY(b.task(t1, &t));
        QCOMPARE(t.title, QString("one!!"));
        QVERIFY(b.task(t2, &t));
        QCOMPARE(t.title, QString("two!"));
    }

    void removeEmitsOnceAndCoversNestedSubtasks()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "dev-a"));
        const QString root = s.addTask(simple("root"));
        Task c = simple("child");
        c.parent = root;
        const QString child = s.addTask(c);
        Task g = simple("grandchild");
        g.parent = child;
        s.addTask(g);
        s.addTask(simple("other"));
        QSignalSpy spy(&s, &Store::changed);
        QVERIFY(s.remove("task", root));
        QCOMPARE(spy.count(), 1);
        QCOMPARE(s.tasks().size(), 1);
        QCOMPARE(s.tasks().first().title, QString("other"));
    }

    // A task that is its own parent, or two that are each other's, can come in
    // from any device's log. subtree() and remove() must still end.
    void subtreeSurvivesParentCycles()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "dev-a"));
        Task self = simple("self");
        self.id = "self";
        self.parent = "self";
        s.addTask(self);
        QCOMPARE(s.subtree("self"), QStringList{"self"});

        Task a = simple("a");
        a.id = "a";
        a.parent = "b";
        Task b = simple("b");
        b.id = "b";
        b.parent = "a";
        Task c = simple("c");
        c.id = "c";
        c.parent = "a";
        s.addTask(a);
        s.addTask(b);
        s.addTask(c);
        QStringList loop = s.subtree("a");
        QCOMPARE(loop.first(), QString("a")); // the task itself first
        loop.sort();
        QCOMPARE(loop, (QStringList{"a", "b", "c"}));

        QVERIFY(s.remove("task", "self"));
        QVERIFY(s.remove("task", "b"));
        QVERIFY(s.tasks().isEmpty());
    }

    void childrenIndexAndCacheFollowChanges()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "dev-a"));
        const QString p = s.addTask(simple("parent"));
        QVERIFY(s.children(p).isEmpty());
        Task c = simple("kid");
        c.parent = p;
        const QString kid = s.addTask(c);
        QCOMPARE(s.children(p).size(), 1);
        s.remove("task", kid);
        QVERIFY(s.children(p).isEmpty());
    }

    void manyTasksStayFast()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "dev-a"));
        for (int i = 0; i < 2000; ++i) {
            s.addTask(simple(QString("task %1").arg(i)));
        }
        QElapsedTimer timer;
        timer.start();
        qsizetype n = 0;
        for (int i = 0; i < 2000; ++i) {
            n += s.tasks().size(); // cached: must not rebuild each time
        }
        QCOMPARE(n, qsizetype(2000) * 2000);
        QVERIFY2(timer.elapsed() < 1000, "tasks() is not cached");
    }

    void undoStackRestoresInReverseAndBatches()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "dev-a"));
        const QString id = s.addTask(simple("a"));
        UndoStack u(2);
        QVERIFY(!u.canUndo());
        QVERIFY(u.undo(&s).isEmpty());
        // Two edits recorded as one entry; the older "before" must win.
        UndoStack::Change c1{"task", id, s.snapshot("task", id, {"title"})};
        s.setTaskFields(id, QJsonObject{{"title", "b"}});
        u.push("Edit", {c1});
        u.extendLast({UndoStack::Change{"task", id, s.snapshot("task", id, {"title"})}});
        s.setTaskFields(id, QJsonObject{{"title", "c"}});
        QSignalSpy spy(&s, &Store::changed);
        QCOMPARE(u.undo(&s), QString("Edit"));
        QCOMPARE(spy.count(), 1);
        Task t;
        QVERIFY(s.task(id, &t));
        QCOMPARE(t.title, QString("a"));
        // History is capped.
        u.push("1", {});
        u.push("2", {});
        u.push("3", {});
        QCOMPARE(u.size(), qsizetype(2));
        QCOMPARE(u.lastText(), QString("3"));
    }

    // A log that can't be opened once (a File Provider placeholder that
    // failed to download, say) is read as soon as it can be, even though its
    // size and time haven't changed since the failed attempt.
    void unreadableLogIsReadOnceReadable()
    {
        QTemporaryDir tmp;
        Store a;
        QVERIFY(a.open(tmp.path(), "dev-a"));
        const QString id = a.addTask(simple("late"));
        const QString path = a.ownLogPath();
        const QFileDevice::Permissions perms = QFile::permissions(path);
        QVERIFY(QFile::setPermissions(path, QFileDevice::Permissions()));
        {
            QFile probe(path);
            if (probe.open(QIODevice::ReadOnly)) {
                QVERIFY(QFile::setPermissions(path, perms));
                QSKIP("File permissions aren't enforced for this user");
            }
        }
        Store b;
        QVERIFY(b.open(tmp.path(), "dev-b"));
        QVERIFY(b.tasks().isEmpty());
        QVERIFY(QFile::setPermissions(path, perms)); // same size, same mtime
        QVERIFY(b.reload());
        Task t;
        QVERIFY(b.task(id, &t));
        QCOMPARE(t.title, QString("late"));
    }

    // Undoing a date change on a month-end task puts its anchor back too, so
    // it still repeats on the 31st (MainWindow records undo with undoSnapshot).
    void undoOfDateEditKeepsAnchor()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "me"));
        Task t = simple("Pay card");
        t.dueDate = QDate(2027, 1, 31);
        t.recur = "every month";
        const QString id = s.addTask(t);
        s.complete(id, QDate(2027, 1, 31));
        QVERIFY(s.task(id, &t));
        QCOMPARE(t.dueDate, QDate(2027, 2, 28));

        UndoStack u;
        const QJsonObject before = s.undoSnapshot("task", id, {"due"});
        QVERIFY(before.contains("anchor"));
        QVERIFY(s.setTaskFields(id, {{"due", "2027-02-20"}}));
        u.push("Change Date", {UndoStack::Change{"task", id, before}});
        u.undo(&s);
        QVERIFY(s.task(id, &t));
        QCOMPARE(t.dueDate, QDate(2027, 2, 28));
        s.complete(id, QDate(2027, 2, 28));
        QVERIFY(s.task(id, &t));
        QCOMPARE(t.dueDate, QDate(2027, 3, 31));

        // Fields without "due" are left as asked.
        QCOMPARE(s.undoSnapshot("task", id, {"title"}).keys(), QStringList{"title"});
    }

    void deviceIdFollowsTheMachine()
    {
        QTemporaryDir tmp;
        const QString dir = tmp.path() + "/config";
        const QString a = deviceIdIn(dir, "machine-a");
        QVERIFY(!a.isEmpty());
        QCOMPARE(deviceIdIn(dir, "machine-a"), a);
        // The config folder copied to another machine (Migration Assistant,
        // a restored backup): that machine gets an id of its own.
        const QString b = deviceIdIn(dir, "machine-b");
        QVERIFY(b != a);
        QCOMPARE(deviceIdIn(dir, "machine-b"), b);
        // Machine unknown: keep the id there is.
        QCOMPARE(deviceIdIn(dir, QByteArray()), b);
    }

    void deviceIdFromBeforeTheMachineCheckIsKept()
    {
        QTemporaryDir tmp;
        QFile f(tmp.path() + "/device-id");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("oldhost-12345678\n");
        f.close();
        QCOMPARE(deviceIdIn(tmp.path(), "machine-a"), QString("oldhost-12345678"));
        QVERIFY(QFile::exists(tmp.path() + "/device-machine"));
        QCOMPARE(deviceIdIn(tmp.path(), "machine-a"), QString("oldhost-12345678"));
    }

    void changedSignalOnExternalWrite()
    {
        QTemporaryDir tmp;
        Store a;
        Store b;
        QVERIFY(a.open(tmp.path(), "dev-a"));
        QVERIFY(b.open(tmp.path(), "dev-b"));
        b.setPollInterval(100);
        QSignalSpy spy(&b, &Store::changed);
        a.addTask(simple("ping"));
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() > 0, 3000);
        QCOMPARE(b.tasks().size(), 1);
    }

    void closeResetsClockForNextFolder()
    {
        // Folder A has seen a timestamp ahead of the wall clock. After
        // switching to folder B, B's writes use B's own clock, not A's.
        QTemporaryDir a;
        QTemporaryDir b;
        const qint64 wall = QDateTime::currentMSecsSinceEpoch();
        const qint64 ahead = wall + 60 * 60 * 1000; // an hour ahead, within the allowed lead
        {
            Store seed;
            seed.setClockForTests([ahead] { return ahead; });
            QVERIFY(seed.open(a.path(), "dev-seed"));
            QVERIFY(!seed.addTask(simple("ahead")).isEmpty());
        }
        Store s;
        s.setClockForTests([wall] { return wall; });
        QVERIFY(s.open(a.path(), "dev-a"));
        QVERIFY(!s.addTask(simple("in a")).isEmpty());
        s.close();
        QVERIFY(s.open(b.path(), "dev-a"));
        QVERIFY(!s.addTask(simple("in b")).isEmpty());

        QFile f(b.path() + "/devices/dev-a.jsonl");
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QList<QByteArray> lines = f.readAll().trimmed().split('\n');
        QVERIFY(!lines.isEmpty());
        for (const QByteArray &line : lines) {
            const qint64 ts = QJsonDocument::fromJson(line).object().value("ts").toInteger();
            QVERIFY2(ts < ahead, qPrintable(QStringLiteral("ts %1 kept folder A's clock").arg(ts)));
        }
    }
};

QTEST_GUILESS_MAIN(TstStore)
#include "tst_store.moc"
