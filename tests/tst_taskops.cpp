// Edits that span a task and its subtasks, or several siblings: one store
// batch each, undo changes that put everything back, and no loops on parent
// cycles from synced data.
#include "Store.hpp"
#include "TaskOps.hpp"
#include "UndoStack.hpp"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace ztodo;

class TstTaskOps : public QObject {
    Q_OBJECT

    static QString add(Store &s, const QString &id, const QString &parent = {}, double order = 0)
    {
        Task t;
        t.id = id;
        t.title = id;
        t.parent = parent;
        t.order = order;
        return s.addTask(t);
    }
    static QStringList titles(const Store &s)
    {
        QStringList out;
        for (const Task &t : s.tasks()) {
            out << t.title;
        }
        return out;
    }
    static void undo(Store &s, const QList<UndoStack::Change> &changes)
    {
        UndoStack u;
        u.push(QStringLiteral("x"), changes);
        u.undo(&s);
    }

private slots:
    void deleteCoversSubtasksAndUndoes()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "dev-a"));
        add(s, "root");
        add(s, "child", "root");
        add(s, "grandchild", "child");
        add(s, "other");
        QSignalSpy spy(&s, &Store::changed);
        const auto changes = taskops::deleteWithSubtasks(s, "root");
        QCOMPARE(spy.count(), 1);
        QCOMPARE(changes.size(), 3);
        QCOMPARE(titles(s), QStringList{"other"});
        undo(s, changes);
        QCOMPARE(s.tasks().size(), 4);
        QVERIFY(taskops::deleteWithSubtasks(s, "missing").isEmpty());
    }

    void deleteSurvivesParentCycles()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "dev-a"));
        add(s, "self", "self");
        add(s, "a", "b");
        add(s, "b", "a");
        QCOMPARE(taskops::deleteWithSubtasks(s, "self").size(), 1);
        QCOMPARE(taskops::deleteWithSubtasks(s, "a").size(), 2);
        QVERIFY(s.tasks().isEmpty());
    }

    void subtasksFollowProjectOnce()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "dev-a"));
        const QString work = s.addProject("Work");
        add(s, "p");
        add(s, "c", "p");
        add(s, "g", "c");
        add(s, "loop", "loop"); // unrelated cycle: not touched, no hang
        QSignalSpy spy(&s, &Store::changed);
        const auto changes = taskops::moveSubtasksToProject(s, "p", work);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(changes.size(), 2); // c and g; not p itself
        Task t;
        QVERIFY(s.task("g", &t));
        QCOMPARE(t.project, work);
        QVERIFY(s.task("p", &t));
        QVERIFY(t.project.isEmpty());
        // Already there: nothing to write.
        QVERIFY(taskops::moveSubtasksToProject(s, "p", work).isEmpty());
        undo(s, changes);
        QVERIFY(s.task("g", &t));
        QVERIFY(t.project.isEmpty());
    }

    void swapDistinctOrders()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "dev-a"));
        add(s, "A", {}, 1);
        add(s, "B", {}, 2);
        add(s, "C", {}, 3);
        QSignalSpy spy(&s, &Store::changed);
        const auto changes = taskops::swapSiblings(s, s.tasks(), 0, 2); // not adjacent
        QCOMPARE(spy.count(), 1);
        QCOMPARE(changes.size(), 2);
        QCOMPARE(titles(s), (QStringList{"C", "B", "A"}));
        undo(s, changes);
        QCOMPARE(titles(s), (QStringList{"A", "B", "C"}));
    }

    void swapTiedOrdersRenumbers()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "dev-a"));
        for (const char *id : {"A", "B", "C", "D"}) {
            add(s, id, {}, 5); // shown by id
        }
        const auto changes = taskops::swapSiblings(s, s.tasks(), 2, 1);
        QCOMPARE(titles(s), (QStringList{"A", "C", "B", "D"}));
        QList<double> orders;
        for (const Task &t : s.tasks()) {
            orders << t.order;
        }
        for (qsizetype k = 1; k < orders.size(); ++k) {
            QVERIFY(orders[k - 1] < orders[k]); // no ties left
        }
        undo(s, changes);
        QCOMPARE(titles(s), (QStringList{"A", "B", "C", "D"}));
    }

    void swapOutOfRangeDoesNothing()
    {
        QTemporaryDir tmp;
        Store s;
        QVERIFY(s.open(tmp.path(), "dev-a"));
        add(s, "A", {}, 1);
        add(s, "B", {}, 2);
        QVERIFY(taskops::swapSiblings(s, s.tasks(), 0, 2).isEmpty());
        QVERIFY(taskops::swapSiblings(s, s.tasks(), -1, 0).isEmpty());
        QVERIFY(taskops::swapSiblings(s, s.tasks(), 1, 1).isEmpty());
        QCOMPARE(titles(s), (QStringList{"A", "B"}));
    }
};

QTEST_GUILESS_MAIN(TstTaskOps)
#include "tst_taskops.moc"
