# Suggestions waiting for a decision

Ideas for Almanac Desktop that came up while working, which need the user's yes first: they
are big, cost money, reach the network, or change a file format. **Nothing here is built.** The user went over the list on
2026-12-12 (the OS's `docs/decisions.md`): what was agreed then is built (books, sketches and photos
last, 2026-12-14); the rest is for later. The
OS's and Studio's are in those repositories' own `docs/suggestions.md`. The week view, contact clean-up, printing and what
changed day by day (4, 6, 7 and 8) were built on 2026-12-13.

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

## 3. The rest of the card (2026-12-12; books, sketches and photos done 2026-12-14)

Still only on the device: voice memos, expenses, texts and GPS tracks. The app could play the
recordings and show the rest as tables, reading only at first.

**Needs your yes for:** Qt Multimedia for sound, a new library to record in the licence notes and in
the downloads (several MB).
**My advice:** expenses and texts first, which need no new library.

## 5. Google, iCloud or a CalDAV server directly (2026-12-12)

Import and export work with files. The DAV Sync app on the device talks to CalDAV and CardDAV
servers; the PC could do the same for people without Wi-Fi set up on the Almanac.

**Needs your yes for:** network access with the user's passwords (kept in the system's
keyring), and Google, which needs a registered app and their review.
**My advice:** not now. The device can do it already; see if anyone asks.
