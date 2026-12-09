#include "TaskOps.hpp"

#include <algorithm>

namespace ztodo::taskops {

namespace {
const QString kTask = QStringLiteral("task");
const QString kOrder = QStringLiteral("order");
const QString kProject = QStringLiteral("project");

// beginBatch()/endBatch() for a scope.
class Batch {
public:
    explicit Batch(Store &s) : m_s(s) { m_s.beginBatch(); }
    ~Batch() { m_s.endBatch(); }
    Batch(const Batch &) = delete;
    Batch &operator=(const Batch &) = delete;

private:
    Store &m_s;
};
} // namespace

QList<Change> deleteWithSubtasks(Store &store, const QString &taskId)
{
    Task t;
    if (!store.task(taskId, &t)) {
        return {};
    }
    // subtree() is exactly the set remove() tombstones.
    QList<Change> changes;
    for (const QString &id : store.subtree(taskId)) {
        changes << Change{kTask, id, {{QStringLiteral("deleted"), false}}};
    }
    if (!store.remove(kTask, taskId)) {
        return {};
    }
    return changes;
}

QList<Change> moveSubtasksToProject(Store &store, const QString &taskId, const QString &project)
{
    QList<Change> changes;
    const QStringList ids = store.subtree(taskId);
    Batch batch(store);
    for (qsizetype i = 1; i < ids.size(); ++i) { // [0] is the task itself
        Task c;
        if (store.task(ids.at(i), &c) && c.project != project) {
            const QJsonObject before = store.snapshot(kTask, c.id, {kProject});
            if (store.setTaskFields(c.id, {{kProject, project}})) {
                changes << Change{kTask, c.id, before};
            }
        }
    }
    return changes;
}

QList<Change> swapSiblings(Store &store, QList<Task> siblings, qsizetype from, qsizetype to)
{
    if (from < 0 || to < 0 || from >= siblings.size() || to >= siblings.size() || from == to) {
        return {};
    }
    QList<double> orders;
    bool strict = true;
    for (qsizetype k = 0; k < siblings.size(); ++k) {
        orders << siblings[k].order;
        if (k > 0 && !(siblings[k - 1].order < siblings[k].order)) {
            strict = false;
        }
    }
    siblings.swapItemsAt(from, to);
    if (!strict) {
        // Sorted (ties included), so this makes them strictly increasing.
        std::sort(orders.begin(), orders.end());
        for (qsizetype k = 1; k < orders.size(); ++k) {
            orders[k] = std::max(orders[k], orders[k - 1] + 1);
        }
    }
    QList<Change> changes;
    Batch batch(store);
    for (qsizetype k = 0; k < siblings.size(); ++k) {
        if (siblings[k].order != orders[k]) {
            const QJsonObject before = store.snapshot(kTask, siblings[k].id, {kOrder});
            if (store.setTaskFields(siblings[k].id, {{kOrder, orders[k]}})) {
                changes << Change{kTask, siblings[k].id, before};
            }
        }
    }
    return changes;
}

} // namespace ztodo::taskops
