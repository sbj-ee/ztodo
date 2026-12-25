// Natural-language dates, recurrence rules and quick add.
#include "DateText.hpp"
#include "QuickAdd.hpp"
#include "Recurrence.hpp"

#include <QTest>

using namespace ztodo;

// Thursday 12 November 2026.
static const QDate kToday(2026, 11, 12);

class TstParsing : public QObject {
    Q_OBJECT

private slots:
    void dates_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QDate>("date");
        QTest::newRow("today") << "today" << kToday;
        QTest::newRow("tod") << "tod" << kToday;
        QTest::newRow("tomorrow") << "Tomorrow" << kToday.addDays(1);
        QTest::newRow("tmr") << "tmr" << kToday.addDays(1);
        QTest::newRow("same weekday") << "thursday" << kToday;
        QTest::newRow("next same weekday") << "next thu" << kToday.addDays(7);
        QTest::newRow("fri") << "fri" << QDate(2026, 11, 13);
        QTest::newRow("monday") << "monday" << QDate(2026, 11, 16);
        QTest::newRow("next week") << "next week" << QDate(2026, 11, 16);
        QTest::newRow("next month") << "next month" << QDate(2026, 12, 1);
        QTest::newRow("in 3 days") << "in 3 days" << QDate(2026, 11, 15);
        QTest::newRow("in 2 weeks") << "in 2 weeks" << QDate(2026, 11, 26);
        QTest::newRow("in 1 month") << "in 1 month" << QDate(2026, 12, 12);
        QTest::newRow("eom") << "eom" << QDate(2026, 11, 30);
        QTest::newRow("nov 20") << "nov 20" << QDate(2026, 11, 20);
        QTest::newRow("November 20th") << "November 20th" << QDate(2026, 11, 20);
        QTest::newRow("20 nov") << "20 nov" << QDate(2026, 11, 20);
        QTest::newRow("past month-day -> next year") << "jan 5" << QDate(2027, 1, 5);
        QTest::newRow("explicit year") << "jan 5 2028" << QDate(2028, 1, 5);
        QTest::newRow("us slash") << "12/25" << QDate(2026, 12, 25);
        QTest::newRow("us slash year") << "3/4/27" << QDate(2027, 3, 4);
        QTest::newRow("iso") << "2027-02-03" << QDate(2027, 2, 3);
    }
    void dates()
    {
        QFETCH(QString, text);
        QFETCH(QDate, date);
        const TextMatch m = findDate(text, kToday);
        QVERIFY2(m.found(), qPrintable(text));
        QCOMPARE(m.date, date);
        QCOMPARE(m.start, 0);
        QCOMPARE(m.length, text.size());
    }

    void noFalseDates()
    {
        QVERIFY(!findDate("Review monthly budget", kToday).found());
        QVERIFY(!findDate("Fix the sunroof", kToday).found());
        QVERIFY(!findDate("Mondays are hard", kToday).found());
        QVERIFY(!findDate("Version 13/45", kToday).found()); // not a valid month
    }

    void times_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QTime>("time");
        QTest::newRow("5pm") << "5pm" << QTime(17, 0);
        QTest::newRow("5:30 pm") << "5:30 pm" << QTime(17, 30);
        QTest::newRow("12am") << "12am" << QTime(0, 0);
        QTest::newRow("12pm") << "12pm" << QTime(12, 0);
        QTest::newRow("at 17:15") << "at 17:15" << QTime(17, 15);
        QTest::newRow("9:05") << "9:05" << QTime(9, 5);
        QTest::newRow("at 9") << "at 9" << QTime(9, 0);
        QTest::newRow("at 3") << "at 3" << QTime(15, 0);
        QTest::newRow("noon") << "noon" << QTime(12, 0);
    }
    void times()
    {
        QFETCH(QString, text);
        QFETCH(QTime, time);
        const TextMatch m = findTime(text);
        QVERIFY2(m.found(), qPrintable(text));
        QCOMPARE(m.time, time);
    }

    void parseDueWhole()
    {
        QDate d;
        QTime t;
        QVERIFY(parseDue("tomorrow 5pm", kToday, &d, &t));
        QCOMPARE(d, kToday.addDays(1));
        QCOMPARE(t, QTime(17, 0));
        QVERIFY(parseDue("", kToday, &d, &t));
        QVERIFY(!d.isValid());
        QVERIFY(!parseDue("tomorrow banana", kToday, &d, &t));
        QVERIFY(parseDue("3pm", kToday, &d, &t));
        QCOMPARE(d, kToday);
    }

    void format()
    {
        QCOMPARE(formatDue(kToday, {}, kToday), QString("Today"));
        QCOMPARE(formatDue(kToday.addDays(1), QTime(17, 0), kToday), QString("Tomorrow 5:00 PM"));
        QCOMPARE(formatDue(kToday.addDays(-1), {}, kToday), QString("Yesterday"));
        QCOMPARE(formatDue(QDate(2026, 11, 16), {}, kToday), QString("Monday"));
        QCOMPARE(formatDue(QDate(2026, 12, 25), {}, kToday), QString("Dec 25"));
        QCOMPARE(formatDue(QDate(2027, 1, 5), {}, kToday), QString("Jan 5 2027"));
    }

    void recurrence_data()
    {
        QTest::addColumn<QString>("rule");
        QTest::addColumn<QDate>("base");
        QTest::addColumn<QDate>("next");
        QTest::newRow("every day") << "every day" << kToday << kToday.addDays(1);
        QTest::newRow("daily") << "daily" << kToday << kToday.addDays(1);
        QTest::newRow("every other day") << "every other day" << kToday << kToday.addDays(2);
        QTest::newRow("every 3 days") << "Every 3 Days" << kToday << kToday.addDays(3);
        QTest::newRow("weekly") << "weekly" << kToday << kToday.addDays(7);
        QTest::newRow("every 2 weeks") << "every 2 weeks" << kToday << kToday.addDays(14);
        QTest::newRow("monthly") << "every month" << QDate(2026, 1, 31) << QDate(2026, 2, 28);
        QTest::newRow("every 15th before") << "every 15th" << kToday << QDate(2026, 11, 15);
        QTest::newRow("every 1st") << "every 1st" << kToday << QDate(2026, 12, 1);
        QTest::newRow("every 31st short month") << "every 31st" << QDate(2026, 11, 1) << QDate(2026, 11, 30);
        QTest::newRow("yearly") << "yearly" << kToday << QDate(2027, 11, 12);
        QTest::newRow("weekday from fri") << "every weekday" << QDate(2026, 11, 13) << QDate(2026, 11, 16);
        QTest::newRow("weekend") << "every weekend" << kToday << QDate(2026, 11, 14);
        QTest::newRow("mon wed fri") << "every mon, wed and fri" << kToday << QDate(2026, 11, 13);
        QTest::newRow("tuesday") << "every tuesday" << kToday << QDate(2026, 11, 17);
    }
    void recurrence()
    {
        QFETCH(QString, rule);
        QFETCH(QDate, base);
        QFETCH(QDate, next);
        const Recurrence r = Recurrence::parse(rule);
        QVERIFY2(r.valid, qPrintable(rule));
        QCOMPARE(r.next(base), next);
    }

    void recurrenceInvalid()
    {
        QVERIFY(!Recurrence::parse("").valid);
        QVERIFY(!Recurrence::parse("sometimes").valid);
        QVERIFY(!Recurrence::parse("every blue moon").valid);
        QVERIFY(!Recurrence::parse("every 0 days").valid);
        QVERIFY(!Recurrence::parse("every 40th").valid);
    }

    void afterCompletion()
    {
        // Overdue daily task done today -> tomorrow, not the day after it was due.
        const Recurrence daily = Recurrence::parse("every day");
        QCOMPARE(daily.afterCompletion(kToday.addDays(-5), kToday), kToday.addDays(1));
        // Weekly done early -> a week after the due date.
        const Recurrence weekly = Recurrence::parse("every week");
        QCOMPARE(weekly.afterCompletion(kToday.addDays(2), kToday), kToday.addDays(9));
        // every! counts from today.
        const Recurrence bang = Recurrence::parse("every! 3 days");
        QVERIFY(bang.fromCompletion);
        QCOMPARE(bang.afterCompletion(kToday.addDays(-10), kToday), kToday.addDays(3));
    }

    // A monthly task on the 31st is cut short in short months but goes back
    // to the 31st afterwards; a yearly Feb 29 task returns in leap years.
    void monthEndDoesNotDrift()
    {
        const Recurrence monthly = Recurrence::parse("every month");
        QCOMPARE(monthly.next(QDate(2027, 1, 31)), QDate(2027, 2, 28));
        QCOMPARE(monthly.next(QDate(2027, 2, 28), 31), QDate(2027, 3, 31));
        QCOMPARE(monthly.next(QDate(2027, 3, 31), 31), QDate(2027, 4, 30));
        QCOMPARE(monthly.next(QDate(2027, 4, 30), 31), QDate(2027, 5, 31));
        QCOMPARE(monthly.next(QDate(2027, 2, 28), 30), QDate(2027, 3, 30));
        // Without an anchor, the old behaviour: the base's own day.
        QCOMPARE(monthly.next(QDate(2027, 2, 28)), QDate(2027, 3, 28));
        // A stale anchor (the date was moved off the month end) is ignored.
        QCOMPARE(monthly.next(QDate(2027, 2, 15), 31), QDate(2027, 3, 15));
        QCOMPARE(Recurrence::anchorFor(QDate(2027, 2, 15), 31), 15);
        QCOMPARE(Recurrence::anchorFor(QDate(2027, 2, 28), 31), 31);
        QCOMPARE(Recurrence::anchorFor(QDate(2027, 3, 31), 30), 31);
        QCOMPARE(Recurrence::anchorFor(QDate(2027, 2, 28), 99), 28);

        const Recurrence quarterly = Recurrence::parse("every 3 months");
        QCOMPARE(quarterly.next(QDate(2027, 2, 28), 31), QDate(2027, 5, 31));

        const Recurrence yearly = Recurrence::parse("every year");
        QCOMPARE(yearly.next(QDate(2028, 2, 29)), QDate(2029, 2, 28));
        QCOMPARE(yearly.next(QDate(2029, 2, 28), 29), QDate(2030, 2, 28));
        QCOMPARE(yearly.next(QDate(2031, 2, 28), 29), QDate(2032, 2, 29));

        // Skipping missed occurrences keeps the anchor throughout.
        QCOMPARE(monthly.afterCompletion(QDate(2027, 1, 31), QDate(2027, 3, 5)), QDate(2027, 3, 31));
        QCOMPARE(monthly.afterCompletion(QDate(2027, 2, 28), QDate(2027, 2, 28), 31), QDate(2027, 3, 31));
        // every! counts from today; the anchor plays no part.
        QCOMPARE(Recurrence::parse("every! month").afterCompletion(QDate(2027, 1, 31), QDate(2027, 2, 10), 31),
                 QDate(2027, 3, 10));
    }

    void firstOccurrence()
    {
        QCOMPARE(Recurrence::parse("every day").first(kToday), kToday);
        QCOMPARE(Recurrence::parse("every monday").first(kToday), QDate(2026, 11, 16));
        QCOMPARE(Recurrence::parse("every thu").first(kToday), kToday);
        QCOMPARE(Recurrence::parse("every 12th").first(kToday), kToday);
        QCOMPARE(Recurrence::parse("every 1st").first(kToday), QDate(2026, 12, 1));
    }

    void quickAdd()
    {
        QuickAdd q = QuickAdd::parse("Call mom tomorrow at 5pm p1 #Family @phone", kToday);
        QCOMPARE(q.title, QString("Call mom"));
        QCOMPARE(q.due, kToday.addDays(1));
        QCOMPARE(q.time, QTime(17, 0));
        QCOMPARE(q.priority, 1);
        QCOMPARE(q.project, QString("Family"));
        QCOMPARE(q.labels, QStringList{"phone"});
        QVERIFY(q.recur.isEmpty());
    }

    void quickAddRecurring()
    {
        QuickAdd q = QuickAdd::parse("Standup every weekday 9:30am #Work", kToday);
        QCOMPARE(q.title, QString("Standup"));
        QCOMPARE(q.recur, QString("every weekday"));
        QCOMPARE(q.due, kToday);
        QCOMPARE(q.time, QTime(9, 30));
        QCOMPARE(q.project, QString("Work"));

        q = QuickAdd::parse("Pay rent every 1st p2 @bills @home_office", kToday);
        QCOMPARE(q.title, QString("Pay rent"));
        QCOMPARE(q.recur, QString("every 1st"));
        QCOMPARE(q.due, QDate(2026, 12, 1));
        QCOMPARE(q.priority, 2);
        QCOMPARE(q.labels, (QStringList{"bills", "home office"}));

        q = QuickAdd::parse("Gym every mon, wed and fri", kToday);
        QCOMPARE(q.title, QString("Gym"));
        QCOMPARE(q.recur, QString("every mon, wed and fri"));
        QCOMPARE(q.due, QDate(2026, 11, 13));
    }

    void quickAddPlain()
    {
        QuickAdd q = QuickAdd::parse("Review monthly budget", kToday);
        QCOMPARE(q.title, QString("Review monthly budget"));
        QVERIFY(!q.due.isValid());
        QCOMPARE(q.priority, 4);
        q = QuickAdd::parse("Email p1@example.com about #3", kToday);
        QCOMPARE(q.priority, 4); // "p1@..." is not a priority token
        q = QuickAdd::parse("today", kToday); // nothing left: keep the text
        QCOMPARE(q.title, QString("today"));
        q = QuickAdd::parse("Dentist on friday", kToday);
        QCOMPARE(q.title, QString("Dentist"));
        QCOMPARE(q.due, QDate(2026, 11, 13));
    }

    void occurrenceLimit_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("title");
        QTest::addColumn<QString>("recur");
        QTest::addColumn<int>("limit");
        QTest::newRow("for 7 times") << "morning checks every day for 7 times" << "morning checks" << "every day" << 7;
        QTest::newRow("7 times") << "morning checks every day 7 times" << "morning checks" << "every day" << 7;
        QTest::newRow("for 7 occurrences") << "morning checks every day for 7 occurrences" << "morning checks"
                                           << "every day" << 7;
        QTest::newRow("7 occurrences") << "morning checks every day 7 occurrences" << "morning checks" << "every day" << 7;
        QTest::newRow("1 time") << "Call mom every day for 1 time" << "Call mom" << "every day" << 1;
        QTest::newRow("1 occurrence") << "Call mom every day 1 occurrence" << "Call mom" << "every day" << 1;
        QTest::newRow("x7") << "morning checks every day x7" << "morning checks" << "every day" << 7;
        QTest::newRow("x 7") << "morning checks every day x 7" << "morning checks" << "every day" << 7;
        QTest::newRow("X7") << "morning checks every day X7" << "morning checks" << "every day" << 7;
        QTest::newRow("×7") << "morning checks every day ×7" << "morning checks" << "every day" << 7;
        QTest::newRow("for 7 days") << "morning checks every day for 7 days" << "morning checks" << "every day" << 7;
        QTest::newRow("7 days") << "morning checks every day 7 days" << "morning checks" << "every day" << 7;
        QTest::newRow("weekly for 4 weeks") << "Report every week for 4 weeks" << "Report" << "every week" << 4;
        QTest::newRow("monthly for 3 months") << "Invoice every month for 3 months" << "Invoice" << "every month" << 3;
        QTest::newRow("yearly for 2 years") << "Renew every year for 2 years" << "Renew" << "every year" << 2;
        QTest::newRow("every 2 days for 5 times") << "Pills every 2 days for 5 times" << "Pills" << "every 2 days" << 5;
        QTest::newRow("weekday list") << "Gym every mon, wed and fri for 6 times" << "Gym" << "every mon, wed and fri" << 6;
        QTest::newRow("every weekday for 5 days") << "Standup every weekday for 5 days" << "Standup" << "every weekday" << 5;
        QTest::newRow("weekdays for 5 days") << "Standup weekdays for 5 days" << "Standup" << "every weekday" << 5;
        QTest::newRow("weekdays 5 times") << "Standup weekdays 5 times" << "Standup" << "every weekday" << 5;
        QTest::newRow("daily 7 times") << "morning checks daily 7 times" << "morning checks" << "daily" << 7;
        QTest::newRow("every!") << "Stretch every! 3 days x4" << "Stretch" << "every! 3 days" << 4;
        QTest::newRow("with tokens") << "morning checks every day x7 p1 #Work @oncall" << "morning checks" << "every day" << 7;
        QTest::newRow("daily with tokens") << "morning checks daily for 7 times #Work" << "morning checks" << "daily" << 7;
        QTest::newRow("with date and time") << "morning checks every day for 7 times starting tomorrow 8am"
                                            << "morning checks starting" << "every day" << 7;
    }
    void occurrenceLimit()
    {
        QFETCH(QString, text);
        QFETCH(QString, title);
        QFETCH(QString, recur);
        QFETCH(int, limit);
        const QuickAdd q = QuickAdd::parse(text, kToday);
        QCOMPARE(q.recur, recur);
        QCOMPARE(q.recurLimit, limit);
        QCOMPARE(q.title, title);
    }

    void occurrenceLimitTokens()
    {
        QuickAdd q = QuickAdd::parse("morning checks every day x7 p1 #Work @oncall", kToday);
        QCOMPARE(q.priority, 1);
        QCOMPARE(q.project, QString("Work"));
        QCOMPARE(q.labels, QStringList{"oncall"});
        QCOMPARE(q.due, kToday);
        q = QuickAdd::parse("morning checks every day for 7 times starting tomorrow 8am", kToday);
        QCOMPARE(q.due, kToday.addDays(1));
        QCOMPARE(q.time, QTime(8, 0));
    }

    // Numbers and count words that aren't a limit right after a repeat rule
    // stay in the title, and unlimited repeats keep no limit.
    void occurrenceLimitNoCollision()
    {
        QuickAdd q = QuickAdd::parse("Read chapter 7 times", kToday);
        QCOMPARE(q.title, QString("Read chapter 7 times"));
        QCOMPARE(q.recurLimit, 0);
        QVERIFY(q.recur.isEmpty());

        q = QuickAdd::parse("Buy 7 apples every day", kToday);
        QCOMPARE(q.title, QString("Buy 7 apples"));
        QCOMPARE(q.recur, QString("every day"));
        QCOMPARE(q.recurLimit, 0);

        q = QuickAdd::parse("Backup x7", kToday);
        QCOMPARE(q.title, QString("Backup x7"));
        QVERIFY(q.recur.isEmpty());

        q = QuickAdd::parse("Plan weekdays", kToday); // bare "weekdays" without a limit
        QCOMPARE(q.title, QString("Plan weekdays"));
        QVERIFY(q.recur.isEmpty());

        q = QuickAdd::parse("Review monthly budget 3 times", kToday);
        QCOMPARE(q.title, QString("Review monthly budget 3 times"));
        QVERIFY(q.recur.isEmpty());

        // Ambiguous or mismatched units are not limits.
        q = QuickAdd::parse("Pills every 2 days for 6 days", kToday);
        QCOMPARE(q.recur, QString("every 2 days"));
        QCOMPARE(q.recurLimit, 0);
        QCOMPARE(q.title, QString("Pills for 6 days"));
        q = QuickAdd::parse("Report every week for 4 days", kToday);
        QCOMPARE(q.recurLimit, 0);
        QCOMPARE(q.title, QString("Report for 4 days"));

        // Zero and out-of-range counts are not limits.
        q = QuickAdd::parse("Walk every day for 0 times", kToday);
        QCOMPARE(q.recurLimit, 0);
        q = QuickAdd::parse("Walk every day x1000", kToday);
        QCOMPARE(q.recurLimit, 0);
        QCOMPARE(q.recur, QString("every day"));

        // "x7" must be a whole word.
        q = QuickAdd::parse("Walk every day x7b", kToday);
        QCOMPARE(q.recurLimit, 0);
        QCOMPARE(q.title, QString("Walk x7b"));
    }

    void repeatSpecParsing()
    {
        RepeatSpec s = RepeatSpec::parse("every day for 7 times");
        QVERIFY(s.valid);
        QCOMPARE(s.rule, QString("every day"));
        QCOMPARE(s.limit, 7);
        s = RepeatSpec::parse("Every Mon, Wed and Fri x3");
        QVERIFY(s.valid);
        QCOMPARE(s.rule, QString("Every Mon, Wed and Fri"));
        QCOMPARE(s.limit, 3);
        s = RepeatSpec::parse("weekdays for 5 days");
        QVERIFY(s.valid);
        QCOMPARE(s.rule, QString("every weekday"));
        QCOMPARE(s.limit, 5);
        s = RepeatSpec::parse("every 2 weeks");
        QVERIFY(s.valid);
        QCOMPARE(s.limit, 0);
        QVERIFY(!RepeatSpec::parse("weekdays").valid);
        QVERIFY(!RepeatSpec::parse("every day for 7 times please").valid);
        QVERIFY(!RepeatSpec::parse("sometimes 3 times").valid);
        QVERIFY(!RepeatSpec::parse("").valid);

        QCOMPARE(occurrenceProgress("every day", 7, 0), QString("1/7"));
        QCOMPARE(occurrenceProgress("every day", 7, 1), QString("2/7"));
        QCOMPARE(occurrenceProgress("every day", 7, 7), QString("7/7"));
        QCOMPARE(occurrenceProgress("every day", 0, 3), QString());
        QCOMPARE(occurrenceProgress("", 7, 0), QString());
    }
};

QTEST_GUILESS_MAIN(TstParsing)
#include "tst_parsing.moc"
