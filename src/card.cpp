#include "card.h"

#include <QDate>
#include <QDir>
#include <QFileInfo>
#include <QTimeZone>

extern "C" {
#include "fs_posix.h"
#include "hal.h"
#include "os/dbindex.h"
#include "os/late.h"
#include "os/os.h"
#include "os/tz.h"
}

Card &Card::instance()
{
    static Card c;
    return c;
}

QString Card::findRoot(const QString &path)
{
    QFileInfo fi(path);
    if (!fi.isDir()) {
        return {};
    }
    QDir d(fi.absoluteFilePath());
    if (d.exists("PDA")) {
        return d.absolutePath();
    }
    if (d.dirName() == "PDA" && d.cdUp()) {
        return d.absolutePath();
    }
    return {};
}

bool Card::open(const QString &folder, const QString &stateDir, bool create, QString *why)
{
    QString root = findRoot(folder);
    if (root.isEmpty()) {
        if (!create) {
            if (why) {
                *why = QObject::tr("%1 has no Almanac data (no PDA folder).").arg(folder);
            }
            return false;
        }
        root = QFileInfo(folder).absoluteFilePath();
        if (!QDir(root).mkpath("PDA")) {
            if (why) {
                *why = QObject::tr("Cannot create a PDA folder in %1.").arg(root);
            }
            return false;
        }
    }
    seal_forget(); // another card's key, or this one's from before: unlocked again by asking
    QDir().mkpath(stateDir);
    fs_posix_set_root(QDir(stateDir).absolutePath().toUtf8().constData());
    fs_posix_set_sd_dir(root.toUtf8().constData());
    hal_fs_init();
    if (!hal_fs_mounted("/sd")) {
        if (why) {
            *why = QObject::tr("Cannot read %1.").arg(root);
        }
        return false;
    }
    // Times shown in the computer's own zone, if the device knows it (else UTC).
    tz_init();
    int z = tz_find(QTimeZone::systemTimeZoneId().constData());
    if (z >= 0) {
        tz_set_device(z);
    }
    late_settle(nullptr); // what the device had not yet written into its big files (os/late.h)
    root_ = root;
    current_ = None;
    return true;
}

int Card::use(Data d, bool reload)
{
    if (!isOpen()) {
        return -1;
    }
    if (d == current_ && !reload) {
        switch (d) {
        case DateBook:
            return dbk_db_count();
        case Address:
            return addr_db_count();
        case ToDo:
            return todo_db_count();
        case Memos:
            return memo_db_count();
        default:
            return 0;
        }
    }
    addr_db_close(); // Address and Date Book keep their files open between reads
    dbk_db_close();
    os_app_heap_release(0);
    current_ = None;
    int n = -1;
    switch (d) {
    case DateBook: {
        const bday_t *list = nullptr; // (first: the date book takes all the memory left)
        const int k = bday_load(&list);
        birthdays_ = QVector<bday_t>(list, list + k);
        os_app_heap_release(0);
        due_.clear();
        if (todo_db_init() && todo_db_load() > 0) {
            for (int i = 0; i < todo_db_count(); i++) {
                const todo_t *t = todo_db_get(i);
                if (!t->done && t->due != TODO_NO_DUE) {
                    due_ << DueTodo{QString::fromUtf8(t->id), QString::fromUtf8(t->text), t->due, t->priority, t->priv};
                }
            }
        }
        os_app_heap_release(0);
        n = dbk_db_init() ? dbk_db_load() : -1;
        break;
    }
    case Address:
        n = addr_db_init() ? addr_db_load() : -1;
        break;
    case ToDo:
        n = todo_db_init() ? todo_db_load() : -1;
        break;
    case Memos:
        n = memo_db_init() ? memo_db_load() : -1;
        break;
    default:
        return 0;
    }
    if (n >= 0) {
        current_ = d;
    }
    return n;
}

void Card::useFolder(const QString &root)
{
    addr_db_close();
    dbk_db_close();
    dbx_forget(); // index copies in memory: the other folder may hold the same files
    os_app_heap_release(0);
    current_ = None;
    fs_posix_set_sd_dir((root.isEmpty() ? root_ : root).toUtf8().constData());
    late_settle(nullptr);
}

int32_t toDays(const QDate &d)
{
    return dt_days_from_civil(d.year(), d.month(), d.day());
}

QDate fromDays(int32_t days)
{
    int y, m, dd;
    dt_civil_from_days(days, &y, &m, &dd);
    return QDate(y, m, dd);
}
