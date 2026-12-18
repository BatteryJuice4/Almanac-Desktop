# Almanac Desktop

The companion app for the Almanac handheld, for Linux, Windows and macOS (Qt 6, C++17).
It works on the device's microSD card (mounted as a drive by USB sync, or in a card
reader), or on any folder that holds a `PDA/` folder (a backup, for example).

## What it does so far

- **Date Book**: month view (days with events underlined), the selected day's events, and
  an editor for the description, date, times, alarm, repeat, note and Private.
  **Repeat** has what the device has (daily, weekly on chosen days, monthly by date or
  weekday, yearly; every so many; an end date) and shows the next dates as you choose.
  A rule from another program that the device can show but not edit is kept as it is
  until you pick another. Deleting a repeating event asks: this date or every date.
  **Separate This Date** makes one date an event of its own, to change it without the
  others. **Week** shows the hours down the side: drag an event to move it, or its lower edge
  to end it later, and double-click an empty place for a new one. A repeating event asks
  whether one date or all of them move. All-day events, birthdays and to-dos that are due
  stand at the top.
- **Address**: list with look-up, every field the device edits, Private, the card's
  stable ID and when it last changed. Birthdays show up in the Date Book.
  **Edit ▸ Clean Up Contacts** finds contacts that are probably there twice (the same name,
  phone number or e-mail) and shows each pair side by side: **Join** makes one card of them,
  **Keep Both** never shows that pair again. The card is backed up before the first change.
  What finds no field goes into the note, and what the Almanac keeps without showing it (a
  photo, a second address) moves along.
- **To Do**: a table (done, priority, due date, text, private); edit in place, new,
  delete, purge completed items. Double-click **Repeat** to make one come back; ticked off, it
  goes on to its next date, as on the device.
- **Memos**: list by title and an editor; Private.

**Find in everything** (Ctrl+F) looks through events, contacts, to-dos and memos at once, by
the device's own rules: every word must be there, and case and accents don't matter. Enter or
a click opens a record, Escape goes back.

**Undo** and **Redo** (Ctrl+Z, Ctrl+Shift+Z) take back any change made since the card was
opened, deletions and imports too. In a text field Ctrl+Z undoes typing first. If a file was
changed by something else in the meantime, the app says so and leaves it alone. A sync, a
restore or opening another card ends what can be undone: after a sync, the changes are on the
Almanac too.

**File ▸ Print** puts a week (a planner page with room to write), a month, the to-dos left to do
or the contacts on paper, or saves them as a PDF.

**View** has a dark look (the default, as in Almanac Studio), a light one, and the system's. **Hide
Private Records** there leaves them out of the lists and of Find. It asks for no password: it only
keeps out a glance, as the card's files are plain text.

Every change is saved to the card at once, through the same C code as the device
(`os/firmware/apps/*/*_db.c`, `os/firmware/os/vtext.c`, `os/firmware/os/json.c`), so the files stay exactly what the
device expects: the parts of a record the device does not understand are kept as they
were, damaged files are shown read-only and never overwritten, and each change gets a
change time (`os/docs/decisions.md`, 2026-11-24). Just opening and browsing a card changes
nothing.

## Sync with the card

Keep a copy of the data on the PC (any folder: open it with File ▸ Open; a new folder is
offered a fresh `PDA/` folder), work on it, and use **File ▸ Sync with Card**
(Ctrl+Shift+S) with the device's card mounted (USB sync, or a card reader). Changes go
both ways (`src/sync.cpp`):

- **Pictures**: the sketches, photos and pictures of the screen on the card, newest first; copy
  one, save copies, or open it in the PC's own program.
- **Books**: what Reader has, and how far each was read. Drop books on it (or **Add Books…**) to put
  them on the card: text, Markdown, EPUB, web pages. Nothing is replaced without asking.
- Before anything is written, a list shows **what the sync will do**: what is deleted and
  where, what was changed on both sides, and what is copied each way. Cancel leaves both
  sides as they are. **File ▸ Show Changes before Syncing** turns the list off and on.
  (Over Bluetooth the Almanac is read first, then the list is shown.)
- Records are matched by their stable IDs (contacts and events by UID, to-dos by `"id"`,
  memos by file name). Records without an ID are given one first, on each side.
- **Mail and texts** go along too (USB sync only: the Bluetooth link has no such kinds): every
  file of Mail's folders (`PDA/mail/`, a `.eml` per message and each folder's state) and each
  text in `PDA/sms/messages.jsonl`, so the PC keeps a copy any mail program can open. Only the
  device writes them: when both sides changed one, the card's copy is kept.
- **App files** (USB sync only): the files a card app names in its manifest's `"sync"`
  (`["*.md", "notes/*.txt"]`, in `PDA/appdata/<id>/`), so they can be edited on the PC too.
  A file changed on both sides is kept twice, the PC's as `<name>-pc.<ext>`.
- A record changed or added on one side is copied to the other; one deleted on one side
  and untouched on the other is deleted there too; one deleted on one side but changed on
  the other comes back.
- A record changed on **both** sides is kept twice: the card's version keeps its ID, the
  PC's becomes a new record (a new ID; a memo `NNNN-pc.md`) on both sides. Nothing is
  ever thrown away by a conflict.
- The first sync of a PC copy is a **merge**: nothing is deleted. If the card later has
  less than half of the records the last sync left on it (another card, or an old
  backup), the app asks whether to merge or sync.
- Records go through the device's own code (a repeating event travels with its moved
  dates), so the parts a record has that the device does not understand are kept. A file
  the device would show read-only (damaged) is left alone on both sides and reported.
- The sync state (a checksum of each side's copy of every record) is kept in the app's
  own data folder, one file per PC copy: nothing extra is written to the card.

## Sync over Bluetooth

**File ▸ Sync over Bluetooth** (Ctrl+Shift+B) syncs the open folder with the Almanac
itself over Bluetooth LE, with the same rules as the card sync. It uses the device's PDA
Link protocol (`os/docs/link.md`, `src/link.cpp`, `src/linksync.cpp`).

- **Pairing, once:** turn Bluetooth on in the Almanac's Settings ▸ Bluetooth and tap
  **Pair Phone**, then pair from the computer's Bluetooth settings (or `bluetoothctl`)
  and type the passkey the Almanac shows. The computer takes the Almanac's one phone
  place. **File ▸ Choose Bluetooth Almanac…** finds Almanacs nearby; the one chosen is
  remembered.
- During a sync the Almanac shows its Phone Sync screen; tapping Cancel there stops it.
- How it works: the device's data is read into a copy on the PC (the "mirror", in the
  app's data folder under `link/`, one per device and PC folder), the card sync runs
  between the PC folder and the mirror, and what changed in the mirror is sent to the
  device. The changed kinds are read back, so the sync state matches what the device
  saved; new memos get the name the device gave them on both sides. Kinds that did not
  change since the last sync (same `rev`) are not read again, so a sync with nothing to
  do is a few short messages.
- If sending stops part way (out of range, cancelled), the next sync is a merge: nothing
  is deleted because of it.
- Tested against the device simulator (`pda-sim`'s `phone socket`) by `test_linksync`;
  untested with a real device until the hardware exists.

## On the command line

`almanac` does much of what the window does from a terminal or a script: list, show and search
records, add memos and to-dos, import and export, sync, back up and restore, install apps, and
transcribe voice memos. `almanac --help` lists the commands; `docs/cli.md` has the details and where
to find it in each download (the AppImage runs it as `… .AppImage cli …`, or through a link called
`almanac`).

## Encrypted private records

When the Almanac encrypts its private records (Security ▸ Encrypt), Desktop shows them as
**🔒 Encrypted**, read-only. **File ▸ Unlock Private Records…** (Ctrl+L) takes the Almanac's Security
password or its recovery code; the records then show and can be edited, and are sealed again as they
are saved. The key stays in memory until **Lock Private Records**, quitting, or opening another
card. Syncs (with a folder, over Wi-Fi or Bluetooth, with calendar accounts) always copy them sealed,
as stored, whether unlocked or not. On the command line, `$ALMANAC_PRIVATE_PASSWORD` unlocks them for
`list`, `show`, `search` and `export`.

## Calendar and contacts accounts

**File ▸ Calendar and Contacts Accounts…** adds a CalDAV/CardDAV account (Nextcloud, Fastmail,
iCloud with an app password, Radicale, Baïkal…): the server's address and sign-in, **Find
Calendars**, then a calendar, task list and address book. **File ▸ Sync Accounts** keeps the open
folder's Date Book, To Do and Address in step with them, both ways, with the same rules as the
Almanac's DAV Sync app: both copies kept when a record changed on both sides, private records sent
only if the account says so, encrypted ones never. `almanac dav-sync` does it from a script.
Details: `docs/dav.md`.

## Voice memos as text

The **Voice** tab lists Voice Memo's recordings (`PDA/voice/`) with their text. **Transcribe**
(chosen recordings) or **Transcribe All New** turns speech into text **on this computer** with
whisper.cpp; nothing recorded is sent anywhere. The first time, **Speech Model…** downloads a
Whisper model once (Tiny 75 MB to Small 466 MB; English-only ones are faster for English; or a
model file of your own) and sets the language spoken. The text can be corrected, copied, or made
into a memo with a link to the recording, and is kept beside it as `PDA/voice/<name>.txt`, where
the Almanac finds it (Voice Memo's Attach to New Memo includes it). whisper.cpp is the submodule
`third_party/whisper.cpp` (`git submodule update --init`); without it Desktop builds with no
transcribing. The test `desktop.transcribe` checks real speech when `ALMANAC_TEST_SPEECH_MODEL`
names a model file (e.g. `ggml-tiny.en.bin`).

## Encrypted backups

**File ▸ Encrypt Backups…** makes each backup one file that only your backup password opens, here
or on any computer with Almanac Desktop. Backups are made without asking for the password (they use
a public key); **Restore from Backup…** lists them with the plain ones and asks for it. **Change
Backup Password…** sets a new one for later backups; older ones keep the password they were made
under. Nobody can open them without it. Format: `docs/backup-format.md`. What Changed… compares
plain backups only.

## The Device page

The **Device** tab shows the Almanac in one place: its battery now and over the last week (time on
the charger shaded) with how long it should last, the space on its card and inside, its OS version,
and the installed apps with any updates (from the store lists already read; **Check for Updates…**
opens the App Store's Updates). It reads the summary the Almanac leaves on its card
(`PDA/.device.json`, `os/docs/link.md` "Device summary"), written at each USB sync and after a
sync over Wi-Fi or Bluetooth (Desktop asks for it then). **Read from Almanac** asks the paired
Almanac for a fresh one over Wi-Fi, or Bluetooth if none is paired over Wi-Fi.

## Sync over Wi-Fi

**File ▸ Sync over Wi-Fi** (Ctrl+Shift+W) does the same over the home network, faster and
without Bluetooth (`os/docs/link.md` "Over Wi-Fi", `src/wifilink.cpp`, `src/wifipicker.cpp`).
Everything sent is encrypted with a key made when pairing.

- **On the Almanac:** Settings ▸ Desktop Sync ▸ On. It must be joined to the same network.
- **Pairing, once:** **File ▸ Choose or Pair Wi-Fi Almanac…** lists the Almanacs found on the
  network (mDNS, `_almanac-link._tcp`; **Add by Address…** if your network hides them: the
  address is shown on the Almanac's Desktop Sync page). On the Almanac tap **Pair Computer…**,
  then **Pair…** here: both screens show the same 6-digit number; say Yes here and tap Pair on
  the Almanac. An Almanac keeps up to four computers; either side can forget the other.
- After that, Sync over Wi-Fi goes straight to the Almanac used last (wherever its address
  moved: it is found again by its id). The pairing keys are in the app's settings.
- Tested against the simulator over a real local socket (`pda-sim --link-port`, the OS's
  `tests/web/desksync.txt`) by `test_linksync`, pairing included; untested with a real device.

## Import and export

**File ▸ Import…** (Ctrl+I) adds files from other programs to the open folder;
**File ▸ Export…** (Ctrl+E) saves files they read (`src/transfer.cpp`):

| | Import | Export |
|---|---|---|
| Calendar | iCalendar `.ics` (Google Calendar, Outlook, Thunderbird, Apple) | `Almanac Calendar.ics` |
| Contacts | vCard `.vcf`; CSV from Google, Outlook or Thunderbird (columns found by name) | `Almanac Contacts.vcf` (Google, Thunderbird, Apple) and `Almanac Contacts (Outlook).csv` (desktop Outlook reads only the first card of a .vcf) |
| To-dos | tasks (VTODO) in an `.ics` (Thunderbird) | `Almanac To Do.ics` |
| Memos | `.txt` / `.md` files, one memo each | a folder of `.txt` files named by title |

- Importing the same file again changes nothing: records are matched by UID, or for
  contacts without one by name plus a shared e-mail or phone number. A changed record is
  updated. A contact matched by name gets the file's non-empty fields filled in through
  the device's own code, so what the file lacks (a photo, a second address) is kept.
- Export can leave out private records. The device keeps one address per contact, so the
  Outlook file has it in the Home columns. To-dos longer than the device's 95 bytes are
  cut on import (and reported); task descriptions are not kept.

## Backup and restore

- **File ▸ Back Up Card** copies the card's whole `PDA/` folder (data, books, sketches,
  installed apps) into a dated folder, `Documents/Almanac Backups/2026-11-24 15.30.12/`
  by default (**File ▸ Backup Folder** changes it), with a small `backup.json` beside the
  copy. A backup is a plain folder: open it with File ▸ Open, or browse it. Backups are
  never deleted by the app.
- **File ▸ Restore from Backup** lists the backups, newest first, and replaces the card's
  `PDA/` folder with the chosen one, after asking. The card is backed up first, and the
  restore is refused if that fails. The copy goes to `PDA.restoring` on the card and is
  swapped in only once it is complete, so a full card, a cancel or a pulled cable leaves
  the card as it was. Files outside `PDA/` are not touched.
- **File ▸ What Changed** goes through the backups, these and the ones the Almanac makes on its
  card at night (`PDA/backup/`), and lists what each one changed: "Dentist. When: Thu 17 Dec
  10:00 → Fri 18 Dec 14:00". **Take Back** makes a single record what it was before. The backups
  themselves are only read.
- After a restore, the next sync with that card is a merge (nothing is deleted), since
  the card is now older than the last sync.

## Apps and firmware

- **File ▸ Apps on Card** lists the apps on a card the way the device's launcher
  will (same code, `os/firmware/os/pkg.c`), with their icons. **Install App…** takes a
  one-file package (a `.pda` file, as the app store has them), checked, unpacked and
  swapped in by the device's own `os/firmware/os/pkgzip.c` (through the card's
  `PDA/.cache/store/`, where the device's Store downloads too). **Install Folder…** takes an
  app folder (`<id>.pda`), checks it as the device would (name, `main.lua`, a valid
  `manifest.json`, an app API this system knows) and copies it into `PDA/apps/`. A newer
  version replaces the installed one after asking; the app's saved data is kept. The
  copy is finished as `<id>.pda.installing` (not listed by the device) and swapped in
  only when complete. There is no set number of apps. **Delete** removes an app and its
  data, like Delete App on the device.
- **File ▸ App Store…** browses app store sources (`os/docs/store.md`): the store's own
  server (`../Almanac-Store`), anyone's site, or a GitHub repository
  (`github.com/OWNER/REPO`). As on the device: **Sources… ▸ Add…** shows the source's key
  fingerprint and asks before trusting it; each list must be signed by its key (checked
  again when read back from the cache; a list it didn't sign is refused and the last
  good one kept); an app's description, icon and package must match the SHA-256 in the
  list. Three tabs like the device's Store: **Apps** (one row an app, with search),
  **Installed** (the card's apps and the source each came from) and **Updates (N)** (an
  **Update** button on each row, and **Update All**). An app's page: **Install** /
  **Update** / **Install Older** / **Replace** on the chosen card (**Card…**) and
  **Remove**; the **Version** to install (every version the source's page lists, each
  checked against the page's SHA-256) and the **Source** (when two or more have the app);
  size, release date, permissions, where the installed copy came from, **Show what's new**
  (a click opens and closes it) and the description (Markdown, no HTML). `--store CARD
  --store-tab updates` (or `apps:ID`) opens it on a tab or an app's page. The sources are kept in this app's data folder (`store.json`,
  `store-cache/`). Where each app came from is kept on the card, in
  `PDA/apps/.origins.json`, through the device's own `os/store.c`: the device's Store
  reads the same file, so updates are offered on either side only from the source an app
  came from. Installing a package file from Apps on Card, or deleting an app, forgets it.
- **File ▸ Update Firmware** takes a `.uf2` file and checks it: RP2350 Arm firmware (not
  RP2040 or RISC-V), starting at the beginning of flash and ending below the top 1 MB,
  where the device keeps its settings. It then waits for the device in update mode (the
  **RP2350** drive) and copies the file to it. The card's data is not touched.


## Building

Needs CMake 3.21+, a C/C++ compiler and Qt 6.2 or later (Qt Base, and Qt Connectivity
for Bluetooth). On Arch Linux: `pacman -S qt6-base qt6-connectivity qt6-tools`.

```bash
git submodule update --init os        # the device OS code
git -C os submodule update --init third_party/sht4x-driver third_party/bme280-driver third_party/scd4x-driver
                                      # only these of its own submodules: the sensor drivers
cmake -S . -B build -G Ninja && cmake --build build
./build/almanac-desktop /run/media/$USER/CARD     # or File > Open Card or Folder
ctest --test-dir build --output-on-failure
```

`--screenshot FILE --tab N` (with `QT_QPA_PLATFORM=offscreen`) saves the window (or the
dialog on top) and quits, for checking it without a screen; `--sync CARD` syncs the open
folder with CARD first, `--backup CARD` backs CARD up, `--restore CARD` shows the restore
window, `--apps CARD [--install-app FOLDER]` the apps window, `--firmware FILE` the firmware
update, `--import FILE` (repeatable) imports, `--export DIR` exports everything, `--link-tcp PORT` syncs over PDA Link with the simulator (`pda-sim` running a script
with `phone socket PORT`, e.g. the OS's `tests/web/link.txt`).

`test_linksync` runs three sync sessions against the simulator built in the OS repo next
to this one (`../Pico-PDA/build-sim/pda-sim`; set `ALMANAC_PDA_SIM` for another). Without
it, only the packet checks run.

## The OS code

The app builds the device's own C code for reading and writing its files, so the two
never disagree. That code comes from the Almanac OS repository, included here as a git
submodule in `os/` and pinned to one commit (the sources listed in
`os/firmware/shared.cmake`). When the OS changes a file format or that code:

```bash
git -C os pull                 # or check out a chosen OS commit
cmake --build build && ctest --test-dir build --output-on-failure
git add os && git commit -m "Update the OS code to <commit>"
```

`-DALMANAC_OS_DIR=/path/to/os-checkout` builds against another checkout instead (for
trying OS changes before they are committed).

## How it is put together

- `core/desktop_hal.c` plus the OS's `tests/unit/fake_hal.c` (built with `PDA_HOST_REAL`) and
  the OS's `sim/fs_posix.c` are the device's HAL on a PC: `/sd` is the card folder
  (`fs_posix_set_sd_dir()`), `/flash` is the app's own data folder (it keeps the time
  zone there), the clock is the computer's, random numbers come from the system.
- The device code holds one data set at a time in its app heap (8 MB here), so the tabs
  take turns (`src/card.cpp`): showing a tab reloads its file. Files changed by the
  device or another program show up on **File ▸ Reload** (F5) or when switching tabs.
- Limits are the device's: 2,000 memos of up to 16 KB, 1,000 to-dos; the contact and
  event limits are about four times the device's.

## Downloads and releases

GitHub Actions (`.github/workflows/build.yml`) builds and tests the app on Linux, Windows and
macOS at every push, makes what people download, and starts each once. The scripts are in
`packaging/`:

| System | Made by | What |
|---|---|---|
| Linux | `appimage.sh` | an AppImage, on Ubuntu 24.04: for systems of 2024 or later, x86-64 |
| Windows | `windows.sh`, `windows.nsi` | an installer (one user, no administrator) and a folder to unzip; MSYS2's MinGW and Qt |
| macOS | `macos.sh` | a disk image, Apple silicon, Homebrew's Qt |

Each has the licence texts in a `licenses` folder (`packaging/notices.sh`): ours, Qt's, and those of
the code built in. None is signed by a known developer, so Windows and macOS warn at the first
start (`packaging/release.md`, the release page's text, says what to do).

**To make a release:** raise the version in `CMakeLists.txt`, commit, push, and wait for green;
then `git tag v0.2.0 && git push origin v0.2.0`. The three systems' files and their checksums
go on a **draft** release, which nobody sees until it is published by hand on GitHub.

After changing `assets/icon.svg`, run `tools/mkicons.py`.

Qt is LGPLv3 and linked dynamically; see `os/docs/third-party.md` and
`os/docs/licensing.md`.

## Licence

GNU GPL version 3 or later ([LICENSE](LICENSE)): you may use, change, share and sell it, and who
passes on a changed version shares its source under the same licence. [EXCEPTIONS.md](EXCEPTIONS.md)
adds two permissions: it may be linked with the Pico's Bluetooth and Wi-Fi libraries, and
**apps and plugins you make with it may have any licence**, also closed or paid ones.
Contributions come under the same terms.
Qt is used under the LGPL version 3.
