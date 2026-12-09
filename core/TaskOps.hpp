#pragma once

#include "Store.hpp"
#include "UndoStack.hpp"

#include <QList>
#include <QString>

namespace ztodo::taskops {

// Edits that touch a task and its subtasks, or several siblings, at once.
// Each writes as one Store batch (one changed()) and returns the undo
// changes for UndoStack. They walk subtasks through Store::subtree(), so a
// parent cycle in synced data can't make them loop. No widgets: tested in
// tst_taskops.

using Change = UndoStack::Change;

// Tombstones the task and all its subtasks.
QList<Change> deleteWithSubtasks(Store &store, const QString &taskId);

// Puts every subtask of taskId (not the task itself) that isn't already
// there into `project` (empty = Inbox).
QList<Change> moveSubtasksToProject(Store &store, const QString &taskId, const QString &project);

// Moves siblings[from] to position `to` by swapping it with siblings[to]
// (adjacent or not). `siblings` is in displayed order. If their order values
// are strictly increasing, the two values are swapped. Equal values (ties
// broken by id) can't be fixed by a swap, so every sibling then gets a
// distinct value in the new sequence. Empty when nothing changed.
QList<Change> swapSiblings(Store &store, QList<Task> siblings, qsizetype from, qsizetype to);

} // namespace ztodo::taskops
