// doubles.h — contacts that are probably there twice (user, 2026-12-13), and joining them.
//
// Importing from Google and Outlook makes doubles. doublesIn() finds pairs with the same name,
// phone number or e-mail; joinContacts() makes one card of two, through the device's own editing
// code. Nothing is dropped without saying so: numbers that find no field go into the note, and
// lines the device keeps but doesn't show (a photo, a second address) move along.
//
// Needs the address book loaded (Card::use(Card::Address)).
#pragma once

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include "card.h"

struct Double {
    int a = -1, b = -1; // records; a is the one that is kept
    QString uidA, uidB;
    QString why; // "Same name and phone number"
    int rank = 0; // the surest first
};

// `apart`: pairs the user keeps as they are (pairKey). Private ones only with `privates`.
QList<Double> doublesIn(const QSet<QString> &apart, bool privates);
QString pairKey(const QString &uidA, const QString &uidB);

// ADDR_EDIT_FIELDS texts for the one card: a's, and what only b has.
QStringList joinedFields(int a, int b);

// Writes `fields` into d.a, moves over what else d.b has and removes d.b; saved. Records have new
// numbers after it. False with a reason: then nothing was changed.
bool joinContacts(const Double &d, const QStringList &fields, QString *why);

// The lines of card `from` that card `into` lacks and the device keeps without showing them all,
// as they stand in the file. (For the tests.)
QByteArray linesToMove(const QByteArray &into, const QByteArray &from, const QStringList &shown);
