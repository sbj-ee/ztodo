// The main window, driven offscreen: quick add, complete, undo, views,
// projects, and a second "device" writing to the same folder.
#include "Appearance.hpp"
#include "AppFont.hpp"
#include "Delegates.hpp"
#include "MainWindow.hpp"
#include "Store.hpp"
#include "DateText.hpp"
#include "SettingsDialog.hpp"
#include "StatsDialog.hpp"
#include "TaskDialog.hpp"
#include "version.hpp"

#include <QApplication>
#include <QFontInfo>
#include <QComboBox>
#include <QFontComboBox>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QSpinBox>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QMenuBar>
#include <QMessageBox>
#include <QListWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QTest>

using namespace ztodo;

class TstUi : public QObject {
    Q_OBJECT

    QTemporaryDir m_config;

    static QStringList titles(QListWidget *list)
    {
        QStringList out;
        for (int i = 0; i < list->count(); ++i) {
            if (!list->item(i)->data(RoleIsHeader).toBool()) {
                out << list->item(i)->data(Qt::AccessibleTextRole).toString();
            }
        }
        return out;
    }
    // The colour the sidebar is painted with (set through its stylesheet).
    static QColor navBackground(QListWidget *nav)
    {
        static const QRegularExpression bg("background:\\s*(#[0-9a-fA-F]{6})");
        const auto m = bg.match(nav->styleSheet());
        return m.hasMatch() ? QColor(m.captured(1)) : QColor();
    }
    static int navCount(QListWidget *nav, const QString &name)
    {
        for (int i = 0; i < nav->count(); ++i) {
            if (nav->item(i)->text() == name) {
                return nav->item(i)->data(RoleCount).toInt();
            }
        }
        return -1;
    }

private slots:
    void initTestCase() { qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8()); }

    void appearanceSwitchesThemeAndRestyles()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
        w.show();
        const QColor before = navBackground(w.nav());

        appearance::apply(appearance::Mode::Dark);
        QCoreApplication::processEvents();
        QVERIFY(QApplication::palette().color(QPalette::Window).lightness() < 128);
        // The sidebar follows: it is explicitly coloured, so it must be re-styled.
        QTRY_VERIFY(navBackground(w.nav()).lightness() < 128);
        // The task list too (its background was once set only at startup, leaving
        // light text on a light list).
        QTRY_VERIFY(w.taskList()->palette().color(QPalette::Base).lightness() < 128);

        appearance::apply(appearance::Mode::Light);
        QCoreApplication::processEvents();
        QVERIFY(QApplication::palette().color(QPalette::Window).lightness() >= 128);
        QTRY_VERIFY(navBackground(w.nav()).lightness() >= 128);
        QTRY_VERIFY(w.taskList()->palette().color(QPalette::Base).lightness() >= 128);

        appearance::apply(appearance::Mode::System); // back to what the platform gave us
        QCoreApplication::processEvents();
        QTRY_COMPARE(navBackground(w.nav()).lightness() < 128, before.lightness() < 128);
    }

    // A dialog (here the Help → Check for Updates message) must not have the
    // same background as the window behind it, or it is hard to see where
    // the window manager draws no strong frame or shadow. It also follows a
    // theme switch while open.
    void dialogsStandOutFromTheMainWindow()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
        w.show();
        QMessageBox box(QMessageBox::Information, "Check for Updates", "You're running the latest version.",
                        QMessageBox::Ok, &w);
        box.show();
        auto contrast = [&] {
            const QColor a = w.palette().color(QPalette::Window);
            const QColor b = box.palette().color(QPalette::Window);
            return std::abs(a.lightness() - b.lightness());
        };
        for (auto mode : {appearance::Mode::Dark, appearance::Mode::Light, appearance::Mode::Dark}) {
            appearance::apply(mode);
            const bool dark = mode == appearance::Mode::Dark;
            // Dark stays dark, light stays light (waited for together with the
            // contrast: the old dialog colour contrasts with the new window too).
            QTRY_VERIFY2(contrast() >= 12 && (box.palette().color(QPalette::Window).lightness() < 128) == dark,
                         qPrintable(QString::number(contrast())));
            // The buttons still stand out from the dialog's own background.
            const QPalette bp = box.palette();
            QVERIFY(std::abs(bp.color(QPalette::Button).lightness() - bp.color(QPalette::Window).lightness()) >= 12);
        }
        appearance::apply(appearance::Mode::System);
        QCoreApplication::processEvents();
    }

    void appearanceModeParsing()
    {
        using appearance::Mode;
        QVERIFY(appearance::parse("dark") == Mode::Dark);
        QVERIFY(appearance::parse(" Light ") == Mode::Light);
        QVERIFY(appearance::parse("garbage") == Mode::System);
        QCOMPARE(appearance::toString(Mode::Dark), QString("dark"));
        QVERIFY(appearance::parse(appearance::toString(Mode::System)) == Mode::System);
    }

    void quickAddCompleteUndo()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
        w.setView(View{ViewKind::Inbox, {}, {}});
        w.show();

        QTest::keyClicks(w.quickAdd(), "Buy milk p1");
        QTest::keyClick(w.quickAdd(), Qt::Key_Return);
        QCOMPARE(titles(w.taskList()), QStringList{"Buy milk"});
        QVERIFY(w.quickAdd()->text().isEmpty());
        QCOMPARE(navCount(w.nav(), "Inbox"), 1);
        const QString id = store.tasks().first().id;
        QCOMPARE(store.tasks().first().priority, 1);

        w.toggleComplete(id);
        QVERIFY(titles(w.taskList()).isEmpty());
        QCOMPARE(navCount(w.nav(), "Inbox"), 0);
        w.undo();
        QCOMPARE(titles(w.taskList()), QStringList{"Buy milk"});
        w.undo(); // the add
        QVERIFY(store.tasks().isEmpty());
    }

    void productivityFollowsCompleteAndUndo()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
        w.show();
        const QString a = w.addFromText("Water plants every day");
        const QString b = w.addFromText("Buy milk");

        // Opened from the View menu.
        QAction *act = w.findChild<QAction *>("productivityAction");
        QVERIFY(act);
        act->trigger();
        StatsDialog *dlg = w.statsDialog();
        QVERIFY(dlg && dlg->isVisible());
        auto value = [dlg](const char *name) { return dlg->findChild<QLabel *>(name)->text(); };
        QCOMPARE(value("statToday"), QStringLiteral("0"));
        QCOMPARE(value("statStreak"), QStringLiteral("0"));

        // Live: a recurring task counts every time, and undo takes it back.
        w.toggleComplete(a);
        w.toggleComplete(a);
        w.toggleComplete(b);
        QCOMPARE(value("statToday"), QStringLiteral("3"));
        QCOMPARE(value("statStreak"), QStringLiteral("1"));
        QCOMPARE(dlg->stats().daily.last(), 3);
        w.undo();
        QCOMPARE(value("statToday"), QStringLiteral("2"));
        // Reopening a done task takes it out of the count.
        w.toggleComplete(b); // done again: 3
        QCOMPARE(value("statToday"), QStringLiteral("3"));
        w.toggleComplete(b); // reopened
        QCOMPARE(value("statToday"), QStringLiteral("2"));
        QVERIFY(value("statProjects").contains("Inbox"));
        // The same window is reused.
        act->trigger();
        QCOMPARE(w.statsDialog(), dlg);
    }

    void sidebarFilledOnOpen()
    {
        // Existing data, no change after the window opens: the sidebar must
        // still list the views, projects and labels with their counts.
        QTemporaryDir data;
        {
            Store before;
            QVERIFY(before.open(data.path(), "test-dev"));
            const QString pid = before.addProject("Work");
            const QString lid = before.addLabel("phone");
            Task t;
            t.title = "Call client";
            t.project = pid;
            t.labels = {lid};
            t.dueDate = QDate::currentDate();
            before.addTask(t);
        }
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
        QCOMPARE(navCount(w.nav(), "Inbox"), 0);
        QCOMPARE(navCount(w.nav(), "Today"), 1);
        QCOMPARE(navCount(w.nav(), "Upcoming"), 0);
        QCOMPARE(navCount(w.nav(), "Completed"), 0);
        QCOMPARE(navCount(w.nav(), "Work"), 1);
        QCOMPARE(navCount(w.nav(), "phone"), 1);
        QVERIFY(w.nav()->currentItem()); // the current view is highlighted
    }

    void todayViewDefaultsToToday()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
        w.setView(View{ViewKind::Today, {}, {}});
        w.addFromText("Stretch");
        QCOMPARE(titles(w.taskList()), QStringList{"Stretch"});
        QCOMPARE(store.tasks().first().dueDate, QDate::currentDate());
    }

    void projectsAndLabelsFromQuickAdd()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
        w.addFromText("Fix sink #Home_Improvement @weekend");
        QVERIFY(!store.findProject("Home Improvement").isEmpty());
        QVERIFY(!store.findLabel("weekend").isEmpty());
        QCOMPARE(navCount(w.nav(), "Home Improvement"), 1);
        QCOMPARE(navCount(w.nav(), "weekend"), 1);
        // In a project view, new tasks go to that project.
        const QString pid = store.findProject("Home Improvement");
        w.setView(View{ViewKind::Project, pid, {}});
        w.addFromText("Paint fence");
        QCOMPARE(titles(w.taskList()), (QStringList{"Fix sink", "Paint fence"}));
    }

    void recurringCompleteMovesOn()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
        w.setView(View{ViewKind::Today, {}, {}});
        const QString id = w.addFromText("Vitamins every day");
        Task t;
        QVERIFY(store.task(id, &t));
        QCOMPARE(t.dueDate, QDate::currentDate());
        w.toggleComplete(id);
        QVERIFY(store.task(id, &t));
        QVERIFY(!t.done);
        QCOMPARE(t.dueDate, QDate::currentDate().addDays(1));
        QVERIFY(titles(w.taskList()).isEmpty()); // moved to tomorrow
    }

    void otherDeviceChangesAppear()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "dev-a"));
        store.setPollInterval(100);
        MainWindow w(&store);
        w.setView(View{ViewKind::Inbox, {}, {}});
        Store other;
        QVERIFY(other.open(data.path(), "dev-b"));
        Task t;
        t.title = "From the Mac";
        other.addTask(t);
        QTRY_COMPARE_WITH_TIMEOUT(titles(w.taskList()), QStringList{"From the Mac"}, 5000);
    }

    // A task that is its own parent (synced from another device's log) used
    // to recurse forever when deleted, building the undo entry.
    void deleteSelfParentTask()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "dev-a"));
        MainWindow w(&store);
        w.setView(View{ViewKind::Inbox, {}, {}});
        Task t;
        t.id = "loop";
        t.title = "Loop";
        t.parent = "loop";
        store.addTask(t);
        QCOMPARE(titles(w.taskList()), QStringList{"Loop"});
        w.deleteTask("loop");
        QVERIFY(store.tasks().isEmpty());
        w.undo();
        QCOMPARE(titles(w.taskList()), QStringList{"Loop"});
    }

    void moveTaskSwapsNeighbours()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "dev-a"));
        MainWindow w(&store);
        w.setView(View{ViewKind::Inbox, {}, {}});
        for (const char *name : {"A", "B", "C"}) {
            Task t;
            t.title = name;
            store.addTask(t);
        }
        QSignalSpy spy(&store, &Store::changed);
        w.moveTask(store.tasks().first().id, +1);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(titles(w.taskList()), (QStringList{"B", "A", "C"}));
        w.undo();
        QCOMPARE(titles(w.taskList()), (QStringList{"A", "B", "C"}));
    }

    // Equal order values (two devices adding at once) are shown by id. The old
    // nudge of 0.001 could fail to move the task or jump past a third one.
    void moveTaskWithTiedOrders()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "dev-a"));
        MainWindow w(&store);
        w.setView(View{ViewKind::Inbox, {}, {}});
        for (const char *id : {"a", "b", "c", "d"}) {
            Task t;
            t.id = id;
            t.title = QString(id).toUpper();
            t.order = 5;
            store.addTask(t);
        }
        QCOMPARE(titles(w.taskList()), (QStringList{"A", "B", "C", "D"}));
        QSignalSpy spy(&store, &Store::changed);
        w.moveTask("c", -1);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(titles(w.taskList()), (QStringList{"A", "C", "B", "D"}));
        w.moveTask("a", +1);
        QCOMPARE(titles(w.taskList()), (QStringList{"C", "A", "B", "D"}));
        w.undo();
        w.undo();
        QCOMPARE(titles(w.taskList()), (QStringList{"A", "B", "C", "D"}));
    }

    // Moving a task to another project takes its subtasks along, in one
    // changed() and one undo step.
    void saveTaskMovesSubtasksInOneBatch()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "dev-a"));
        MainWindow w(&store);
        const QString proj = store.addProject("Work");
        Task p;
        p.title = "Parent";
        const QString pid = store.addTask(p);
        Task c;
        c.title = "Child";
        c.parent = pid;
        const QString cid = store.addTask(c);
        Task g;
        g.title = "Grandchild";
        g.parent = cid;
        const QString gid = store.addTask(g);

        Task edited;
        QVERIFY(store.task(pid, &edited));
        edited.project = proj;
        QSignalSpy spy(&store, &Store::changed);
        w.saveTask(pid, edited);
        QCOMPARE(spy.count(), 1);
        for (const QString &id : {pid, cid, gid}) {
            Task t;
            QVERIFY(store.task(id, &t));
            QCOMPARE(t.project, proj);
        }
        w.undo();
        for (const QString &id : {pid, cid, gid}) {
            Task t;
            QVERIFY(store.task(id, &t));
            QVERIFY(t.project.isEmpty());
        }
    }

    void searchView()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
        w.addFromText("Call the bank");
        w.addFromText("Water plants");
        w.setView(View{ViewKind::Search, {}, "bank"});
        QCOMPARE(titles(w.taskList()), QStringList{"Call the bank"});
    }

    void menuBarStaysInWindow()
    {
        // With a global-menu service on the session bus, Qt hides an in-window
        // menu bar unless it is told not to; then Settings is unreachable.
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
#if !defined(Q_OS_MACOS)
        QVERIFY(!w.menuBar()->isNativeMenuBar());
#endif
        QStringList menus;
        for (QAction *a : w.menuBar()->actions()) {
            menus << a->text();
        }
        QCOMPARE(menus, (QStringList{"&File", "&Edit", "&View", "&Settings", "&Help"}));
        auto *settings = w.findChild<QMenu *>("settingsMenu");
        QVERIFY(settings);
        auto *prefs = w.findChild<QAction *>("preferencesAction");
        QVERIFY(prefs);
        QCOMPARE(prefs->shortcut(), QKeySequence("Ctrl+,"));
        auto *autoUpdate = w.findChild<QAction *>("autoUpdateAction");
        QVERIFY(autoUpdate && autoUpdate->isCheckable());
        autoUpdate->setChecked(true);
        autoUpdate->setChecked(false);
        QVERIFY(!AppSettings::load().checkForUpdatesOnStartup);
        autoUpdate->setChecked(true);
        QVERIFY(AppSettings::load().checkForUpdatesOnStartup);
    }

    void windowTitleShowsVersion()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
        const QString v = QString::fromLatin1(kVersionString);
        w.setView(View{ViewKind::Inbox, {}, {}});
        QCOMPARE(w.windowTitle(), QString("ztodo %1 — Inbox").arg(v));
        w.setView(View{ViewKind::Today, {}, {}});
        QCOMPARE(w.windowTitle(), QString("ztodo %1 — Today").arg(v));
        QCOMPARE(MainWindow::windowTitleFor(QString()), QString("ztodo %1").arg(v));
    }

    void dueEditTextRoundTrips()
    {
        const QDate today = QDate::currentDate();
        for (int delta : {-40, -2, -1, 0, 1, 3, 6, 7, 30, 400}) {
            const QDate d = today.addDays(delta);
            for (const QTime &tm : {QTime(), QTime(17, 30)}) {
                QDate back;
                QTime backT;
                const QString s = TaskDialog::dueEditText(d, tm, today);
                QVERIFY2(parseDue(s, today, &back, &backT), qPrintable(s));
                QCOMPARE(back, d);
                QCOMPARE(backT, tm);
            }
        }
    }

    void taskDialogMnemonicLabelsHaveBuddies()
    {
        // addRow(QString, QLayout*) used to create Due/Repeat labels with no
        // buddy, so the mnemonic '&' was shown literally in the dialog.
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        Task t;
        t.title = "Sample";
        TaskDialog dlg(&store, t, false);

        auto *dueLabel = dlg.findChild<QLabel *>("dueLabel");
        auto *recurLabel = dlg.findChild<QLabel *>("recurLabel");
        QVERIFY(dueLabel);
        QVERIFY(recurLabel);
        QCOMPARE(dueLabel->buddy(), static_cast<QWidget *>(dlg.dueEdit()));
        auto *recur = dlg.findChild<QLineEdit *>("recur");
        QVERIFY(recur);
        QCOMPARE(recurLabel->buddy(), static_cast<QWidget *>(recur));

        for (auto *label : dlg.findChildren<QLabel *>()) {
            if (label->text().contains(QLatin1Char('&'))) {
                QVERIFY2(label->buddy(),
                         qPrintable(QStringLiteral("label '%1' (%2) has no buddy")
                                        .arg(label->text(), label->objectName())));
            }
        }
    }


    void countLimitedQuickAddAndCompletion()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
        w.setView(View{ViewKind::Inbox, {}, {}});
        w.show();

        // The preview shows the limit next to the repeat rule.
        w.quickAdd()->setText("morning checks every day for 7 times");
        auto *preview = w.findChild<QLabel *>("quickPreview");
        QVERIFY(preview);
        QVERIFY2(preview->text().contains("↻ every day · 7 times"), qPrintable(preview->text()));
        QVERIFY2(preview->text().contains("morning checks"), qPrintable(preview->text()));

        const QString id = w.addFromText("morning checks every day for 7 times");
        Task t;
        QVERIFY(store.task(id, &t));
        QCOMPARE(t.title, QString("morning checks"));
        QCOMPARE(t.recur, QString("every day"));
        QCOMPARE(t.recurLimit, 7);
        QCOMPARE(t.occurrenceProgress(), QString("1/7"));

        QAction *act = w.findChild<QAction *>("productivityAction");
        QVERIFY(act);
        act->trigger();
        StatsDialog *stats = w.statsDialog();
        QVERIFY(stats);
        auto today = [stats] { return stats->findChild<QLabel *>("statToday")->text(); };

        for (int i = 1; i < 7; ++i) {
            w.toggleComplete(id);
            QVERIFY(store.task(id, &t));
            QVERIFY(!t.done);
            QCOMPARE(t.recurDone, i);
            QCOMPARE(t.dueDate, QDate::currentDate().addDays(i));
        }
        QCOMPARE(t.occurrenceProgress(), QString("7/7"));
        QCOMPARE(today(), QStringLiteral("6"));
        w.toggleComplete(id); // the 7th
        QVERIFY(store.task(id, &t));
        QVERIFY(t.done);
        QCOMPARE(today(), QStringLiteral("7"));
        w.undo(); // undo the last occurrence
        QVERIFY(store.task(id, &t));
        QVERIFY(!t.done);
        QCOMPARE(t.occurrenceProgress(), QString("7/7"));
        QCOMPARE(t.dueDate, QDate::currentDate().addDays(6));
        QCOMPARE(today(), QStringLiteral("6"));
    }

    void countLimitedEditDialog()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
        Task t;
        t.title = "morning checks";
        t.recur = "every day";
        t.dueDate = QDate::currentDate();
        t.recurLimit = 7;
        t.recurDone = 1;
        const QString id = store.addTask(t);
        QVERIFY(store.task(id, &t));

        {
            TaskDialog dlg(&store, t, false);
            auto *limit = dlg.findChild<QSpinBox *>("recurLimit");
            auto *label = dlg.findChild<QLabel *>("recurLimitLabel");
            auto *recur = dlg.findChild<QLineEdit *>("recur");
            auto *hint = dlg.findChild<QLabel *>("recurLimitHint");
            QVERIFY(limit && label && recur && hint);
            QCOMPARE(label->buddy(), static_cast<QWidget *>(limit));
            QVERIFY(limit->isEnabled());
            QCOMPARE(limit->value(), 7);
            QCOMPARE(limit->text(), QString("7"));
            QVERIFY2(hint->text().contains("on occurrence 2/7"), qPrintable(hint->text()));
            limit->setValue(0);
            QCOMPARE(limit->text(), QString("Unlimited"));
            QVERIFY(hint->text().contains("until you stop it"));
            recur->setText("every day for 3 times");
            QCOMPARE(dlg.result().recurLimit, 0); // not accepted yet
            QMetaObject::invokeMethod(recur, "editingFinished");
            QCOMPARE(recur->text(), QString("every day"));
            QCOMPARE(limit->value(), 3);
            recur->setText("");
            QVERIFY(!limit->isEnabled());
        }

        // Save a lowered limit through the window: 3 with 1 done -> on 2/3.
        {
            TaskDialog dlg(&store, t, false);
            dlg.findChild<QSpinBox *>("recurLimit")->setValue(3);
            dlg.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
            QCOMPARE(dlg.result().recurLimit, 3);
            QCOMPARE(dlg.result().recurDone, 1);
            w.saveTask(id, dlg.result());
        }
        QVERIFY(store.task(id, &t));
        QCOMPARE(t.recurLimit, 3);
        QCOMPARE(t.occurrenceProgress(), QString("2/3"));

        // Lowered to the occurrences already done: saving completes it.
        Task n = t;
        n.recurLimit = 1;
        w.saveTask(id, n);
        QVERIFY(store.task(id, &t));
        QVERIFY(t.done);
        QCOMPARE(store.completions().size(), 0); // an edit is not a completion

        // Raised again: the finished task goes on.
        n = t;
        n.recurLimit = 4;
        w.saveTask(id, n);
        QVERIFY(store.task(id, &t));
        QVERIFY(!t.done);
        QCOMPARE(t.occurrenceProgress(), QString("2/4"));
        w.undo();
        QVERIFY(store.task(id, &t));
        QVERIFY(t.done);
        QCOMPARE(t.recurLimit, 1);

        // Clearing the limit clears the count.
        w.undo(); // back to open, limit 3
        QVERIFY(store.task(id, &t));
        QVERIFY(!t.done);
        n = t;
        n.recurLimit = 0;
        n.recurDone = 0;
        w.saveTask(id, n);
        QVERIFY(store.task(id, &t));
        QCOMPARE(t.recurLimit, 0);
        QCOMPARE(t.recurDone, 0);
        QVERIFY(t.occurrenceProgress().isEmpty());
        w.undo();
        QVERIFY(store.task(id, &t));
        QCOMPARE(t.recurLimit, 3);
        QCOMPARE(t.recurDone, 1);
    }

    void fontSettingsRoundTrip()
    {
        const AppSettings previous = AppSettings::load();
        AppSettings a = previous;
        QCOMPARE(AppSettings{}.fontFamily, QString());
        QCOMPARE(AppSettings{}.fontSize, QString("medium"));

        a.fontFamily = QStringLiteral("DejaVu Sans");
        a.fontSize = QStringLiteral("large");
        a.save();
        AppSettings b = AppSettings::load();
        QCOMPARE(b.fontFamily, QString("DejaVu Sans"));
        QCOMPARE(b.fontSize, QString("large"));

        a.fontFamily = QStringLiteral("system");
        a.fontSize = QStringLiteral("SMALL");
        a.save();
        b = AppSettings::load();
        QCOMPARE(b.fontFamily, QString());
        QCOMPARE(b.fontSize, QString("small"));

        a.fontSize = QStringLiteral("huge");
        a.save();
        QCOMPARE(AppSettings::load().fontSize, QString("medium"));
        previous.save();
    }

    void fontSizeMapping()
    {
        using appFont::Size;
        QCOMPARE(appFont::pointSizeFor(Size::Medium, 11.0), 11.0);
        QCOMPARE(appFont::pointSizeFor(Size::Small, 11.0), 9.0);
        QCOMPARE(appFont::pointSizeFor(Size::Large, 11.0), 13.0);
        QCOMPARE(appFont::pointSizeFor(Size::Small, 8.0), 8.0);
        QCOMPARE(appFont::pointSizeFor(Size::Small, 9.0), 8.0);
        QVERIFY(appFont::parseSize("small") == Size::Small);
        QVERIFY(appFont::parseSize(" LARGE ") == Size::Large);
        QVERIFY(appFont::parseSize("garbage") == Size::Medium);
        QCOMPARE(appFont::sizeToString(Size::Small), QString("small"));
        QVERIFY(appFont::parseSize(appFont::sizeToString(Size::Medium)) == Size::Medium);
        QVERIFY(appFont::isSystemFamily(QString()));
        QVERIFY(appFont::isSystemFamily(QStringLiteral(" System ")));
        QVERIFY(!appFont::isSystemFamily(QStringLiteral("DejaVu Sans")));
        const QFont resolved = appFont::resolve(QStringLiteral("Times New Roman"), Size::Medium);
        QCOMPARE(resolved.family(), QString("Times New Roman"));
    }

    void fontApplyChangesAppFont()
    {
        appFont::apply(QString(), appFont::Size::Medium);
        const qreal mid = appFont::systemDefault().pointSizeF() > 0
            ? QFontInfo(appFont::systemDefault()).pointSizeF()
            : QFontInfo(QApplication::font()).pointSizeF();
        const qreal large = appFont::pointSizeFor(appFont::Size::Large, mid);
        const qreal small = appFont::pointSizeFor(appFont::Size::Small, mid);

        appFont::apply(QString(), appFont::Size::Large);
        QCOMPARE(QApplication::font().pointSizeF(), large);

        appFont::apply(QString(), appFont::Size::Small);
        QCOMPARE(QApplication::font().pointSizeF(), small);

        appFont::apply(QStringLiteral("Times New Roman"), appFont::Size::Medium);
        QCOMPARE(QApplication::font().family(), QString("Times New Roman"));
        QCOMPARE(QApplication::font().pointSizeF(), appFont::pointSizeFor(appFont::Size::Medium, mid));

        appFont::apply(QString(), appFont::Size::Medium);
        QCOMPARE(QApplication::font().pointSizeF(), appFont::pointSizeFor(appFont::Size::Medium, mid));
    }

    void fontApplyUpdatesMainWindowTitle()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
        w.show();
        appFont::apply(QString(), appFont::Size::Medium);
        QCoreApplication::processEvents();
        auto *title = w.findChild<QLabel *>("viewTitle");
        QVERIFY(title);
        const qreal before = title->font().pointSizeF();
        appFont::apply(QString(), appFont::Size::Large);
        QCoreApplication::processEvents();
        QVERIFY(title->font().pointSizeF() > before);
        appFont::apply(QString(), appFont::Size::Medium);
        QCoreApplication::processEvents();
        QCOMPARE(title->font().pointSizeF(), before);
    }

    void settingsDialogMnemonicLabelsHaveBuddies()
    {
        SettingsDialog dlg(AppSettings{}, false);
        auto *fontLabel = dlg.findChild<QLabel *>("fontFamilyLabel");
        auto *sizeLabel = dlg.findChild<QLabel *>("fontSizeLabel");
        auto *font = dlg.findChild<QFontComboBox *>("fontFamily");
        auto *size = dlg.findChild<QComboBox *>("fontSize");
        QVERIFY(fontLabel);
        QVERIFY(sizeLabel);
        QVERIFY(font);
        QVERIFY(size);
        QCOMPARE(fontLabel->buddy(), static_cast<QWidget *>(font));
        QCOMPARE(sizeLabel->buddy(), static_cast<QWidget *>(size));
        QCOMPARE(font->currentIndex(), 0);
        QCOMPARE(size->currentData().toString(), QString("medium"));

        for (auto *label : dlg.findChildren<QLabel *>()) {
            if (label->text().contains(QLatin1Char('&'))) {
                QVERIFY2(label->buddy(),
                         qPrintable(QStringLiteral("label '%1' (%2) has no buddy")
                                        .arg(label->text(), label->objectName())));
            }
        }
    }

    // Each window returns to the view it was showing before its own search.
    void searchReturnsEachWindowToItsOwnView()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow a(&store);
        MainWindow b(&store);
        auto *sa = a.findChild<QLineEdit *>("search");
        auto *sb = b.findChild<QLineEdit *>("search");
        QVERIFY(sa && sb);
        a.setView(View{ViewKind::Upcoming, {}, {}});
        b.setView(View{ViewKind::Inbox, {}, {}});
        sa->setText("x");
        QCOMPARE(a.view().kind, ViewKind::Search);
        sb->setText("y");
        QCOMPARE(b.view().kind, ViewKind::Search);
        sa->clear();
        QCOMPARE(a.view().kind, ViewKind::Upcoming);
        sb->clear();
        QCOMPARE(b.view().kind, ViewKind::Inbox);
    }

    // Saving a subtask into another project in the Edit dialog detaches it
    // from its parent (as Move To does); its own subtasks move with it.
    void saveTaskDetachesSubtaskFromParentInOtherProject()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "dev-a"));
        MainWindow w(&store);
        const QString work = store.addProject("Work");
        const QString home = store.addProject("Home");
        Task p;
        p.title = "Parent";
        p.project = work;
        const QString pid = store.addTask(p);
        Task c;
        c.title = "Child";
        c.parent = pid;
        c.project = work;
        const QString cid = store.addTask(c);
        Task g;
        g.title = "Grandchild";
        g.parent = cid;
        g.project = work;
        const QString gid = store.addTask(g);

        Task edited;
        QVERIFY(store.task(cid, &edited));
        edited.project = home;
        w.saveTask(cid, edited);
        Task t;
        QVERIFY(store.task(cid, &t));
        QCOMPARE(t.project, home);
        QVERIFY(t.parent.isEmpty());
        QVERIFY(store.task(gid, &t));
        QCOMPARE(t.project, home);
        QCOMPARE(t.parent, cid);
        w.undo();
        QVERIFY(store.task(cid, &t));
        QCOMPARE(t.project, work);
        QCOMPARE(t.parent, pid);
        QVERIFY(store.task(gid, &t));
        QCOMPARE(t.project, work);

        // Moved to its parent's own project: still its subtask.
        QVERIFY(store.task(cid, &edited));
        edited.project = work;
        w.saveTask(cid, edited);
        QVERIFY(store.task(cid, &t));
        QCOMPARE(t.parent, pid);
    }

    void raisingLimitClearsDoneAtOnReopen()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
        Task t;
        t.title = "checks";
        t.recur = "every day";
        t.dueDate = QDate::currentDate();
        t.recurLimit = 2;
        t.recurDone = 1;
        const QString id = store.addTask(t);
        Task n = t;
        n.recurLimit = 1;
        w.saveTask(id, n);
        QVERIFY(store.task(id, &t));
        QVERIFY(t.done);
        QVERIFY(t.doneAt.isValid());
        n = t;
        n.recurLimit = 3;
        w.saveTask(id, n);
        QVERIFY(store.task(id, &t));
        QVERIFY(!t.done);
        QVERIFY(!t.doneAt.isValid());
        w.undo();
        QVERIFY(store.task(id, &t));
        QVERIFY(t.done);
        QVERIFY(t.doneAt.isValid());
    }

    void failedQuickAddLeavesNoNewProjectOrLabel()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "dev-a"));
        MainWindow w(&store);
        // This device's log can't be written: every write fails.
        const QString log = data.path() + "/devices/dev-a.jsonl";
        QFile seed(log);
        QVERIFY(seed.open(QIODevice::WriteOnly));
        seed.close();
        QVERIFY(QFile::setPermissions(log, QFileDevice::ReadOwner));
        QSignalSpy errors(&store, &Store::error);
        const QString id = w.addFromText("Buy milk #Errands @shop");
        QVERIFY(QFile::setPermissions(log, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        QVERIFY(id.isEmpty());
        QVERIFY(!errors.isEmpty());
        QCOMPARE(store.projects().size(), 0);
        QCOMPARE(store.labels().size(), 0);
        QCOMPARE(store.tasks().size(), 0);
    }

    void repeatedSyncNowCoalescesReloads()
    {
        QTemporaryDir data;
        Store store;
        QVERIFY(store.open(data.path(), "test-dev"));
        MainWindow w(&store);
        auto active = [&w] {
            int n = 0;
            for (QTimer *t : w.findChildren<QTimer *>()) {
                n += t->isActive() && t->isSingleShot() ? 1 : 0;
            }
            return n;
        };
        const int before = active();
        w.runSyncCommand();
        const int once = active();
        w.runSyncCommand();
        w.runSyncCommand();
        QCOMPARE(active(), once);
        QVERIFY(once >= before + 3); // the delayed reloads are pending
    }
};

QTEST_MAIN(TstUi)
#include "tst_ui.moc"
