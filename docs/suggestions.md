# Suggestions waiting for a decision

Ideas for Almanac Desktop that came up while working, which need the user's yes first: they
are big, cost money, reach the network, or change a file format. **Nothing here is built.** The user went over the list on
2026-12-12 (the OS's `docs/decisions.md`): downloads, the week view, and books, sketches and photos
are agreed and come in that order; the rest is for later. The
OS's and Studio's are in those repositories' own `docs/suggestions.md`.

## 1. Downloads people can install (2026-12-12)

GitHub already builds a Windows folder and a macOS disk image on every push, but they are
hidden in the build results, unsigned, and there is none for Linux. A release page with an
AppImage, a Windows installer and the disk image would let people who don't build software
use it.

**Needs your yes for:** publishing releases, and whether to pay for signing (an Apple developer
account is about $99 a year; a Windows certificate often costs more). Unsigned, Windows warns
and macOS refuses until the user allows it by hand.
**My advice:** start unsigned and say so on the page. Decide for Studio at the same time.

## 2. Sync by itself when the card appears (2026-12-12)

Plug the Almanac in, and the app offers to sync, or just does it when the list of changes has
no deletions and nothing changed on both sides.

**Needs your yes for:** the app staying open in the background (a tray icon), and syncing
without a click.
**My advice:** offer it (a bar at the top, "Almanac connected. Sync?") without a tray icon
first. Wait until USB sync has been tried on the real device.

## 3. The rest of the card (2026-12-12)

The card also holds sketches, photos, voice memos, expenses, texts, GPS tracks and books. The
app could show them in a **Files** tab: look at pictures, play recordings, see expenses as a
table, drop books in. Reading only, except for adding books, at first.

**Needs your yes for:** the size of it (about as much as what the app does now), and Qt
Multimedia for sound, a new library to record in the licence notes.
**My advice:** books, sketches and photos first, which need no new library.

## 4. A week view, and to-dos with a date in the calendar (2026-12-12)

The Date Book shows a month and one day. On a big screen a week with hours down the side, where
events are dragged to move them, is what people expect from a desktop calendar.

**Needs your yes for:** the design; it would be the largest screen in the app.
**My advice:** yes, after 1. It's what would make the app nicer than editing on the device.

## 5. Google, iCloud or a CalDAV server directly (2026-12-12)

Import and export work with files. The DAV Sync app on the device talks to CalDAV and CardDAV
servers; the PC could do the same for people without Wi-Fi set up on the Almanac.

**Needs your yes for:** network access with the user's passwords (kept in the system's
keyring), and Google, which needs a registered app and their review.
**My advice:** not now. The device can do it already; see if anyone asks.

## 6. Clean up contacts (2026-12-13)

Importing from Google and Outlook makes doubles. A window that shows likely pairs (the same phone
number, e-mail or name), side by side, with Join and Keep Both; a backup is made first.

**Needs your yes for:** nothing but the time. **My advice:** yes, after the week view.

## 7. Print (2026-12-13)

A month, a week, a list of contacts or a to-do list on paper or as PDF. Qt can do both without a
new library.

**Needs your yes for:** nothing but the time. **My advice:** yes, with the week view, which is
most of the work.

## 8. What changed, day by day (2026-12-13)

Backups are whole folders. A list of what each backup changed ("Dentist moved to Friday"), and
taking back a single record instead of the whole card.

**Needs your yes for:** nothing but the time. **My advice:** later, together with the device's own
trash and backups (the OS's suggestions 5 and 6).
