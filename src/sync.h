// sync.h — two-way sync between the PC's copy (the library) and an Almanac card.
//
// Records are matched by their stable IDs (vCard / iCalendar UID, to-do "id", memo file
// name; docs/decisions.md 2026-11-24) and compared with how each side looked after the
// last sync (the "base", one line per record with a checksum of each side's copy):
//
//   changed on one side only        -> copied to the other side
//   new on one side                 -> copied to the other side
//   deleted on one side, unchanged  -> deleted on the other side
//   deleted on one, changed on other -> the changed copy comes back
//   changed on both, differently    -> both kept: the card's copy keeps the ID on both
//                                      sides, the PC's copy becomes a new record (new ID)
//                                      on both sides
//
// Mail (every file under PDA/mail/) and texts (each line of PDA/sms/messages.jsonl) are
// synced the same way, but only the device writes them, so when both sides changed one the
// card's copy is kept (docs in records.h). Card apps' own files that their manifest's "sync"
// names (PDA/appdata/<id>/) are synced too; a conflict keeps both (records.h, KApp).
//
// A merge (the first sync, or a card that does not look like the last one) has no base:
// nothing is deleted, records only on one side are copied, different copies of the same
// record are both kept. All file reading and writing goes through the device's own code
// (firmware/apps/*/*_db.c), so both sides stay files the device reads.
#pragma once

#include <QList>
#include <QStringList>

// One thing a sync does (or would do: Sync::plan).
struct SyncStep {
    enum What { ToCard, ToPc, DeleteOnCard, DeleteOnPc, KeepBoth };
    What what;
    QString kind;  // "Date Book"
    QString title; // of the record
};

struct SyncResult {
    int toCard = 0, toPc = 0;        // records copied (new or changed)
    int deletedCard = 0, deletedPc = 0;
    int conflicts = 0;               // records kept twice
    QStringList log;                 // one line per change, for the user
    QList<SyncStep> steps;           // the same, for a list
    QStringList errors;              // kinds that could not be synced, and why
    bool ok() const
    {
        return errors.isEmpty();
    }
    int changes() const
    {
        return toCard + toPc + deletedCard + deletedPc + conflicts;
    }
};

class Sync
{
  public:
    // pcRoot and cardRoot hold PDA/ folders; the base is kept in baseFile.
    Sync(const QString &pcRoot, const QString &cardRoot, const QString &baseFile);

    // True if there is no base yet (the first sync: a merge).
    bool firstSync() const;
    // Data kinds whose card side has fewer than half of the records the last sync left
    // there (a different card, or one restored from an old backup): merge instead.
    QStringList unfamiliarKinds();

    // Only memos, contacts, events and to-dos (the Bluetooth sync: the PDA Link has no
    // mail or texts). Without it a sync copies Mail's folders and the saved texts too.
    void recordsOnly()
    {
        kinds_ = 4;
    }

    // Syncs memos, contacts, events, to-dos, mail, texts and card apps' files. `merge`: never
    // delete (see above).
    SyncResult run(bool merge);
    // What run() would do now. Writes nothing on either side.
    SyncResult plan(bool merge);

  private:
    SyncResult work(bool merge, bool dry);
    int kinds() const
    {
        return kinds_;
    }
    QString pc_, card_, baseFile_;
    int kinds_ = 7; // rec::KAll
};
