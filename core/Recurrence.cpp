#include "Recurrence.hpp"

#include "DateText.hpp"

#include <QRegularExpression>

#include <algorithm>

namespace ztodo {

QString recurrencePattern()
{
    const QString wd = weekdayPattern();
    const QString list = QStringLiteral("%1(?:\\s*(?:,\\s*and|,|and|&)\\s*%1)*").arg(wd);
    return QStringLiteral("\\b(?:(?:every!?)\\s+(?:other\\s+(?:day|week|month|year)|\\d{1,3}\\s+(?:days?|weeks?|months?|years?)"
                          "|day|week|month|year|weekday|workday|weekend|\\d{1,2}(?:st|nd|rd|th)|%1)"
                          "|daily|weekly|monthly|yearly|annually)\\b")
        .arg(list);
}

Recurrence Recurrence::parse(const QString &textIn)
{
    Recurrence r;
    QString t = textIn.trimmed().toLower();
    t.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    if (t.isEmpty()) {
        return r;
    }
    if (t == QLatin1String("daily")) {
        t = QStringLiteral("every day");
    } else if (t == QLatin1String("weekly")) {
        t = QStringLiteral("every week");
    } else if (t == QLatin1String("monthly")) {
        t = QStringLiteral("every month");
    } else if (t == QLatin1String("yearly") || t == QLatin1String("annually")) {
        t = QStringLiteral("every year");
    }
    if (t.startsWith(QLatin1String("every! "))) {
        r.fromCompletion = true;
        t = t.mid(7);
    } else if (t.startsWith(QLatin1String("every "))) {
        t = t.mid(6);
    } else {
        return r;
    }
    t = t.trimmed();

    auto unitOf = [](const QString &w, Unit *u) {
        if (w.startsWith(QLatin1String("day"))) {
            *u = Unit::Day;
        } else if (w.startsWith(QLatin1String("week"))) {
            *u = Unit::Week;
        } else if (w.startsWith(QLatin1String("month"))) {
            *u = Unit::Month;
        } else if (w.startsWith(QLatin1String("year"))) {
            *u = Unit::Year;
        } else {
            return false;
        }
        return true;
    };

    static const QRegularExpression nUnits(QStringLiteral("^(\\d{1,3}) (days?|weeks?|months?|years?)$"));
    static const QRegularExpression other(QStringLiteral("^other (day|week|month|year)$"));
    static const QRegularExpression single(QStringLiteral("^(day|week|month|year)$"));
    static const QRegularExpression nth(QStringLiteral("^(\\d{1,2})(st|nd|rd|th)$"));
    if (auto m = nUnits.match(t); m.hasMatch()) {
        r.interval = m.captured(1).toInt();
        r.valid = r.interval > 0 && unitOf(m.captured(2), &r.unit);
        return r;
    }
    if (auto m = other.match(t); m.hasMatch()) {
        r.interval = 2;
        r.valid = unitOf(m.captured(1), &r.unit);
        return r;
    }
    if (auto m = single.match(t); m.hasMatch()) {
        r.valid = unitOf(m.captured(1), &r.unit);
        return r;
    }
    if (auto m = nth.match(t); m.hasMatch()) {
        r.unit = Unit::Month;
        r.monthDay = m.captured(1).toInt();
        r.valid = r.monthDay >= 1 && r.monthDay <= 31;
        return r;
    }
    if (t == QLatin1String("weekday") || t == QLatin1String("workday")) {
        r.unit = Unit::Weekdays;
        r.weekdays = {1, 2, 3, 4, 5};
        r.valid = true;
        return r;
    }
    if (t == QLatin1String("weekend")) {
        r.unit = Unit::Weekdays;
        r.weekdays = {6, 7};
        r.valid = true;
        return r;
    }
    // A list of weekday names.
    static const QRegularExpression word(weekdayPattern());
    QString rest = t;
    rest.replace(QRegularExpression(QStringLiteral("(,|\\band\\b|&)")), QStringLiteral(" "));
    const QStringList parts = rest.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &p : parts) {
        const auto m = word.match(p);
        if (!m.hasMatch() || m.capturedLength() != p.size()) {
            return Recurrence{};
        }
        const int d = weekdayFromName(p);
        if (!r.weekdays.contains(d)) {
            r.weekdays << d;
        }
    }
    std::sort(r.weekdays.begin(), r.weekdays.end());
    r.unit = Unit::Weekdays;
    r.valid = !r.weekdays.isEmpty();
    return r;
}

namespace {
QDate dayInMonth(int year, int month, int day)
{
    // The 31st in a 30-day month is the last day of that month.
    const QDate first(year, month, 1);
    return QDate(year, month, std::min(day, first.daysInMonth()));
}
} // namespace

int Recurrence::anchorFor(const QDate &due, int anchorDay)
{
    if (!due.isValid()) {
        return 0;
    }
    if (anchorDay > due.day() && anchorDay <= 31 && due.day() == due.daysInMonth()) {
        return anchorDay;
    }
    return due.day();
}

QDate Recurrence::next(const QDate &base, int anchorDay) const
{
    if (!valid || !base.isValid()) {
        return {};
    }
    switch (unit) {
    case Unit::Day:
        return base.addDays(interval);
    case Unit::Week:
        return base.addDays(7LL * interval);
    case Unit::Month: {
        if (monthDay > 0) {
            QDate d = dayInMonth(base.year(), base.month(), monthDay);
            if (d <= base) {
                const QDate n = base.addMonths(1);
                d = dayInMonth(n.year(), n.month(), monthDay);
            }
            return d;
        }
        const QDate d = base.addMonths(interval);
        return dayInMonth(d.year(), d.month(), anchorFor(base, anchorDay));
    }
    case Unit::Year: {
        const QDate d = base.addYears(interval);
        return dayInMonth(d.year(), d.month(), anchorFor(base, anchorDay));
    }
    case Unit::Weekdays:
        for (int i = 1; i <= 7; ++i) {
            const QDate d = base.addDays(i);
            if (weekdays.contains(d.dayOfWeek())) {
                return d;
            }
        }
        return {};
    }
    return {};
}

QDate Recurrence::first(const QDate &today) const
{
    if (!valid) {
        return {};
    }
    if (unit == Unit::Weekdays && !weekdays.contains(today.dayOfWeek())) {
        return next(today);
    }
    if (unit == Unit::Month && monthDay > 0) {
        return next(today.addDays(-1));
    }
    return today;
}

QDate Recurrence::afterCompletion(const QDate &due, const QDate &today, int anchorDay) const
{
    if (!valid) {
        return {};
    }
    const bool fromToday = fromCompletion || !due.isValid();
    // Every step keeps the same day of the month, even through a short month.
    const int anchor = fromToday ? 0 : anchorFor(due, anchorDay);
    QDate d = next(fromToday ? today : due, anchor);
    // Skip occurrences that are already in the past (an overdue daily task
    // moves to tomorrow, not to the day after it was due).
    for (int guard = 0; d.isValid() && d <= today && guard < 10000; ++guard) {
        d = next(d, anchor);
    }
    return d;
}


int matchOccurrenceLimit(const QString &after, const Recurrence &r, int *count)
{
    *count = 0;
    if (!r.valid) {
        return 0;
    }
    static const QRegularExpression counted(
        QStringLiteral("^\\s+(?:for\\s+)?(\\d{1,4})\\s*(times?|occurrences?)(?![\\p{L}\\p{N}])"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression times(QStringLiteral("^\\s*[x×]\\s*(\\d{1,4})(?![\\p{L}\\p{N}])"),
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression units(
        QStringLiteral("^\\s+(?:for\\s+)?(\\d{1,4})\\s*(days?|weeks?|months?|years?)(?![\\p{L}\\p{N}])"),
        QRegularExpression::CaseInsensitiveOption);
    auto accept = [&](const QRegularExpressionMatch &m) {
        const int n = m.captured(1).toInt();
        if (n < 1 || n > kMaxOccurrences) {
            return 0;
        }
        *count = n;
        return int(m.capturedEnd());
    };
    if (const auto m = counted.match(after); m.hasMatch()) {
        return accept(m);
    }
    if (const auto m = times.match(after); m.hasMatch()) {
        return accept(m);
    }
    // "for 6 days" after "every 2 days" could mean 6 days or 3 occurrences.
    if (r.interval != 1) {
        return 0;
    }
    if (const auto m = units.match(after); m.hasMatch()) {
        const QString u = m.captured(2).toLower();
        const bool dayLike = r.unit == Recurrence::Unit::Day || r.unit == Recurrence::Unit::Weekdays;
        const bool ok = (u.startsWith(QLatin1String("day")) && dayLike)
                        || (u.startsWith(QLatin1String("week")) && r.unit == Recurrence::Unit::Week)
                        || (u.startsWith(QLatin1String("month")) && r.unit == Recurrence::Unit::Month)
                        || (u.startsWith(QLatin1String("year")) && r.unit == Recurrence::Unit::Year);
        return ok ? accept(m) : 0;
    }
    return 0;
}

RepeatSpec RepeatSpec::parse(const QString &text)
{
    RepeatSpec s;
    const QString t = text.trimmed();
    if (t.isEmpty()) {
        return s;
    }
    static const QRegularExpression ws(QStringLiteral("\\s+"));
    // Longest rule prefix first, so "every mon, wed and fri 3 times" keeps the
    // whole weekday list. The limit, if any, must be the rest of the text.
    QList<qsizetype> ends;
    for (auto it = ws.globalMatch(t); it.hasNext();) {
        ends << it.next().capturedStart();
    }
    ends << t.size();
    for (auto it = ends.crbegin(); it != ends.crend(); ++it) {
        const QString head = t.left(*it);
        const bool bareWeekdays = head.compare(QLatin1String("weekdays"), Qt::CaseInsensitive) == 0
                                  || head.compare(QLatin1String("workdays"), Qt::CaseInsensitive) == 0;
        const QString rule = bareWeekdays ? QStringLiteral("every weekday") : head;
        const Recurrence r = Recurrence::parse(rule);
        if (!r.valid) {
            continue;
        }
        const QString tail = t.mid(*it);
        if (tail.trimmed().isEmpty()) {
            if (bareWeekdays) {
                continue;
            }
            s.valid = true;
            s.rule = head;
            s.recurrence = r;
            return s;
        }
        int count = 0;
        const int len = matchOccurrenceLimit(tail, r, &count);
        if (len > 0 && tail.mid(len).trimmed().isEmpty()) {
            s.valid = true;
            s.rule = rule;
            s.recurrence = r;
            s.limit = count;
            return s;
        }
        // The longest prefix that is a rule decides; a shorter one would
        // leave rule words in the tail.
        return s;
    }
    return s;
}

QString occurrenceProgress(const QString &recur, int limit, int done)
{
    if (limit <= 0 || !Recurrence::parse(recur).valid) {
        return {};
    }
    const int current = std::clamp(done + 1, 1, limit);
    return QStringLiteral("%1/%2").arg(current).arg(limit);
}

} // namespace ztodo
