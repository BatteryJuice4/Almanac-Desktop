// transfer.h — import and export in the files other programs use (Google, Outlook,
// Thunderbird, Apple):
//
//   calendar   iCalendar .ics (VEVENT), both ways
//   contacts   vCard .vcf both ways (Google, Thunderbird, Apple); CSV export with
//              Outlook's columns (desktop Outlook reads only the first card of a .vcf);
//              CSV import from Google, Outlook or Thunderbird (columns found by name)
//   to-dos     iCalendar tasks (VTODO, Thunderbird's format), both ways
//   memos      plain text files, both ways
//
// Imported records go into the PC folder through the device's own code. A record that
// is already there (same UID; for contacts without one, the same name and e-mail or
// phone) is updated if it differs and otherwise left alone, so importing the same file
// twice does not duplicate anything.
#pragma once

#include <QStringList>

extern "C" {
#include "apps/todo/todo_db.h"
}

namespace transfer
{

// A to-do as an iCalendar VTODO (no VCALENDAR around it), DTSTAMP `now`; a sub-item's parent as
// RELATED-TO. And back: the first VTODO in `ics` (false if it has no summary); `cut` when its
// text was too long, `longRule` when its repeat rule was.
QByteArray vtodoOf(const todo_t &t, const QByteArray &now);
bool todoFromVtodo(const QByteArray &ics, todo_t *out, bool *cut = nullptr, bool *longRule = nullptr);

struct ImportResult {
    int added = 0, updated = 0, unchanged = 0;
    QStringList notes;  // things worth telling the user (cut text, rows skipped)
    QStringList errors;
    bool ok() const
    {
        return errors.isEmpty();
    }
};

// Imports one file (.ics, .vcf, .csv, .txt, .md) into the folder holding PDA/.
ImportResult importFile(const QString &pcRoot, const QString &file);
// The file types importFile() takes, for a file dialog.
QString importFilter();

struct ExportOptions {
    bool calendar = true, contactsVcf = true, contactsCsv = true, todos = true, memos = true;
    bool skipPrivate = false; // leave out private records
};

// Writes the chosen files into `dir` (replacing files of the same names). Returns the
// paths written; problems go to `errors`.
QStringList exportTo(const QString &pcRoot, const QString &dir, const ExportOptions &opt,
                     QStringList *errors);
// The names exportTo() writes for `opt` (to warn before replacing them).
QStringList exportNames(const ExportOptions &opt);

} // namespace transfer
