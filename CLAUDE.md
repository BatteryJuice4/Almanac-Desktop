# CLAUDE.md — Almanac Desktop

The PC companion app for the **Almanac** handheld (a DIY PDA in the Palm IIIxe spirit;
"Almanac" is a placeholder product name). Like JPilot: view and edit the device's date
book, contacts, to-dos and memos, sync them with the device's card, back the card up,
install apps and firmware. Qt 6 Widgets, C++17, one code base for Linux, Windows and
macOS. **Not Electron** (user's choice); not Tauri (no Web Bluetooth in its webviews).

The device OS lives in its **own repository** (user, 2026-11-24: keep the OS and the
desktop app in separate repos). It is included here as the git submodule `os/`, pinned
to a commit. Its `os/CLAUDE.md` is the project-wide plan (roadmap Phase 11 is this app)
and holds the rules on file formats, licensing and trademarks that apply here too.

---

## Build and test

```bash
git submodule update --init os        # the device OS code
git -C os submodule update --init third_party/sht4x-driver third_party/bme280-driver third_party/scd4x-driver
                                      # only these of its own submodules: the sensor drivers
cmake -S . -B build -G Ninja && cmake --build build
./build/almanac-desktop [card-or-folder]
ctest --test-dir build --output-on-failure
# Without a screen: the window, or the dialog on top, saved as a PNG
QT_QPA_PLATFORM=offscreen ./build/almanac-desktop FOLDER --tab N [--sync CARD] --screenshot out.png
```

Needs Qt 6.2+ (qt6-base, qt6-connectivity). `test_linksync` needs the OS repo's simulator
built (`../Pico-PDA/build-sim/pda-sim`, or `-DALMANAC_PDA_SIM=`); without it only packets
are tested. The project drive is
nearly full: check free space before installing anything large.

## Rules

1. **File reading and writing goes through the device's own C code** (`os/firmware/apps/*/*_db.c`,
   `os/firmware/os/vtext.c`, `json.c`, `recid.c`; listed in `os/firmware/shared.cmake`),
   never a second parser in C++. The PC and the device must always agree on the files.
2. **Never edit files under `os/` here.** Changes to shared code or file formats are made
   in the OS repo (asking the user first for a file format change, per its CLAUDE.md),
   committed there, then the submodule is moved forward here (`git -C os pull`, build,
   test, `git add os`). For trying an OS change first: `-DALMANAC_OS_DIR=<checkout>`.
3. **Nothing new on the card** without the user's approval: a new file or folder on the
   card counts as a file-format change. The app's own state (sync base, settings) lives
   in its data folder (`QStandardPaths::AppLocalDataLocation`).
4. **Never lose data:** damaged files are shown read-only and never overwritten; a sync
   conflict keeps both versions; anything that deletes or overwrites in bulk (restore,
   firmware update) asks first and, where it can, keeps a copy.
5. Qt is **LGPLv3**: link it dynamically; any new Qt module or library is recorded in
   `os/docs/third-party.md` and `os/docs/licensing.md` (via the OS repo).
6. Look at a screenshot (`--screenshot`) of any new window or dialog before calling it done.
7. Small commits that build and pass `ctest`. End commit messages with the
   Co-Authored-By line the session asks for.
8. Style: the repo's `.clang-format` (4-space indent); C++ classes `CamelCase`, members
   `name_`; user-facing text in plain, short sentences, wrapped in `tr()`.

## Layout

```
src/        the app: main window, one tab per data set, card access, sync (records.h: one
            side of a sync; link.cpp + linksync.cpp: PDA Link over Bluetooth or TCP);
            repeatedit (repeat and alarm editors), history (undo, by file contents), finder
            (search in everything), weekview (the week with its hours; calendartab saves what
            it asks for), printout (pages drawn in points, for paper, PDF and preview),
            doubles + cleanup (contacts that are there twice), changes (what changed between
            backups; they are read from a scratch copy, never in place), theme (Studio's palettes: keep the two alike).
            All but main.cpp is the library almanac_ui, so that tests can use the window
core/       desktop_hal.c: the device HAL on a PC (clock, random, app heap, logging)
tests/      test_card (editing), test_sync, test_backup, test_apps (apps and UF2 checks),
            test_linksync (packets; sync with pda-sim), test_transfer (import/export),
            test_window (the window itself: repeats, undo, search, the sync's list;
            DESKTOP_SHOT_DIR=DIR saves pictures)
packaging/  what people download: AppImage, Windows installer and zip, macOS disk image (README
            "Downloads and releases"); assets/: the icon (tools/mkicons.py makes its files)
docs/       suggestions.md: ideas that wait for the user's yes
os/         the Almanac OS repo (submodule, pinned)
```

## Progress (Phase 11 in `os/CLAUDE.md`)

- [x] View and edit a card or folder (2026-11-24); repeats, alarms, one
      date of a series (2026-12-12, `src/repeatedit.cpp`).
- [x] Undo and redo, search in everything, the list of changes before a sync, dark and light
      looks (2026-12-12). A new kind of change must be saved inside a `History::Change`, and
      whatever replaces the files in bulk must call `History::clear()`.
- [x] View ▸ Hide Private Records, no password (user, 2026-12-12; `hidesPrivate()` in `src/tab.h`).
      A new list or bulk delete must ask it: what isn't shown isn't deleted.
- [x] A week with hours, printing, contact clean-up, what changed between backups, birthdays and
      repeating to-dos (2026-12-13, the user's yes to all the ideas of that day).
- [x] Pictures (sketches, photos) and Books tabs (2026-12-14, `src/picturestab.cpp`, `src/bookstab.cpp`):
      looking, copying out, and adding books; nothing there is changed or deleted.
- [x] Two-way sync with the card, keeping both copies on a conflict (2026-11-24).
- [x] Backup and restore of the card's `PDA/` folder (2026-11-24, `src/backup.cpp`).
- [x] Install Lua apps (`.pda`) and firmware updates (UF2) (2026-11-24, `src/apps.cpp`,
      `src/firmware.cpp`, `src/dialogs.cpp`; the UF2 copy is untested with a real device).
- [x] Sync over Bluetooth LE (PDA Link, `os/docs/link.md`) (2026-11-24, `src/linksync.cpp`;
      tested against the simulator over TCP, untested with real Bluetooth hardware).
- [x] Sync over Wi-Fi (PDA Link over TCP, mDNS, pairing with a code, AES-256-GCM through the
      OS's `os/linksec.c`) (2026-12-18, `src/wifilink.cpp`, `src/wifipicker.cpp`; tested against
      the simulator's `--link-port` by `test_linksync`, untested with a real device).
- [x] The Device page (2026-12-18, `src/devicetab.cpp`): battery and its history, space, OS version,
      apps and updates, from the device's `PDA/.device.json` or its `device` link request.
- [x] Encrypted backups (2026-12-18, `src/cryptbackup.cpp`, `docs/backup-format.md`): one
      `.almanac-backup` file each, X25519 + AES-256-GCM in 1 MB pieces, the private key locked by
      the password (PBKDF2, 600,000 rounds) and carried in every file; `test_backup`.
- [x] Voice memos as text (2026-12-18, `src/transcribe.cpp`, `src/voicetab.cpp`): whisper.cpp
      (submodule `third_party/whisper.cpp`, MIT, CPU only, always -O2), models downloaded by the
      user, text in `PDA/voice/<name>.txt`; `test_transcribe` (speech with
      `ALMANAC_TEST_SPEECH_MODEL`), `test_window` voiceTab.
- [x] The command-line tool `almanac` (2026-12-18, `src/cli.cpp`, `docs/cli.md`): records, add,
      import/export, sync, backups, apps, voice text; the window's settings and sync state; in
      every download (AppImage `cli` or a link named `almanac`); `test_cli` runs it.
- [x] Calendar and contacts accounts (2026-12-18, `src/dav.cpp`, `src/davdialog.cpp`, `docs/dav.md`):
      CalDAV/CardDAV discovery and two-way sync of Date Book, To Do and Address, DAV Sync's rules
      (the Apps repo's `plan.rs`; keep them the same), state per account/folder/kind in the app data;
      File ▸ Sync Accounts, `almanac accounts` / `dav-sync`; `test_dav` against `tests/dav_server.py`.
      The VTODO conversion is `transfer::vtodoOf` / `todoFromVtodo`, shared with import/export.
      Untested against a real service.
- [x] Encrypted private records (2026-12-18): File ▸ Unlock/Lock Private Records (the OS's `seal.c`,
      password or recovery code, key in memory only); shut records shown as `encryptedName()` and
      read-only in every tab; **every rec::Side holds the key aside (`SealHold`) except those that show
      records** (CLI, exports: `Side(root, false)`), and lists use `*_export_kept` so sealed records
      sync as stored; CLI `$ALMANAC_PRIVATE_PASSWORD`; `test_window` encryptedRecords.
- [x] Import / export for Google, Outlook, Thunderbird (standard files) (2026-11-24,
      `src/transfer.cpp`, `tests/test_transfer.cpp`).
- [x] Windows and macOS builds (2026-12-01): GitHub Actions on every push
      (github.com/BatteryJuice4/Almanac-Desktop, public), tests pass on all three; artifacts: Windows folder with Qt,
      macOS `.dmg`, unsigned. Not yet run by a person on Windows or a Mac.
- [ ] Downloads (user, 2026-12-12): `packaging/`, made and started by every CI run; a `v*` tag puts
      them on a draft release. The AppImage was made and started on this PC. The first release
      is a draft on GitHub (2026-12-14; the user publishes it). (The OS repo is public since 2026-12-12: who gets the app can get all its source.)
