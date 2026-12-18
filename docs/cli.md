# `almanac`, the command-line tool

Almanac Desktop on the command line, for scripts and for people who live in a terminal. It uses
the window's own code (the device's file formats through `records.h`, the sync, backups,
import/export, apps, voice memo text) and the window's settings: the same sync state, backup
folder, backup encryption and speech model. Code: `src/cli.cpp`; test: `tests/test_cli.cpp`.

## Where it is

- **Linux (AppImage):** `Almanac-Desktop-…AppImage cli COMMAND …`, or make a link named
  `almanac` to the AppImage (`ln -s ~/Apps/Almanac-Desktop-*.AppImage ~/.local/bin/almanac`) and
  run `almanac COMMAND …`.
- **Windows:** `almanac.exe` in the installed folder (`%LOCALAPPDATA%\Programs\Almanac Desktop`).
- **macOS:** `"/Applications/Almanac Desktop.app/Contents/MacOS/almanac"`.
- **A build:** `build/almanac`.

## The card

`--card DIR` (the card, or a folder holding `PDA/`), else `$ALMANAC_CARD`, else the folder
Almanac Desktop opened last.

## Commands

| Command | What it does |
|---|---|
| `info` | records of each kind, apps, recordings, and the device's last summary (battery, OS) |
| `list memos\|contacts\|events\|todos [--private]` | ID, a tab, the title; private records only with `--private` |
| `show KIND ID` | the record as stored: Markdown, vCard, iCalendar or the to-do's JSON |
| `search TEXT` | kind, ID and title of every record holding TEXT (any case) |
| `add memo [TEXT]` | a new memo from TEXT or standard input; prints its file name |
| `add todo TEXT [--due YYYY-MM-DD] [--priority 1-5]` | a new to-do; prints its ID |
| `import FILE...` | `.ics`, `.vcf`, CSV from Google, Outlook or Thunderbird, memos as text |
| `export DIR [--no-private]` | the calendar and to-dos as `.ics`, contacts as `.vcf` and Outlook `.csv`, memos as text |
| `sync PCDIR [--merge] [--dry-run]` | the two-way sync between a folder on this computer and the card; `--dry-run` only says what it would do |
| `backup [--to DIR]` | a dated backup, encrypted when File ▸ Encrypt Backups… is on; prints its path |
| `backups [--in DIR]` | the backups, newest first |
| `restore BACKUP` | replaces the card's PDA folder (the card is backed up first); an encrypted backup asks for its password, or reads `$ALMANAC_BACKUP_PASSWORD` |
| `apps` / `install PACKAGE` / `uninstall ID` | card apps (`.pda` files or folders) |
| `accounts` | the calendar and contacts accounts added in the window: name, what each keeps in step, its address |
| `dav-sync [ACCOUNT...] [--verbose]` | syncs the card with those accounts (all without names; `docs/dav.md`); an account with no remembered password takes `$ALMANAC_DAV_PASSWORD`; `--verbose` lists each change |
| `voice` | the recordings, and whether each has text |
| `transcribe [NAME...] [--all] [--model FILE] [--language CODE]` | text for the named recordings, or all without text, on this computer (the speech model chosen in the window, or `--model`) |
| `text NAME` | a recording's text |

Encrypted private records (the Almanac's Security ▸ Encrypt) list as sealed text unless
`$ALMANAC_PRIVATE_PASSWORD` holds the Security password or the recovery code; `sync` and `dav-sync`
copy them sealed either way.

Every listing command takes `--json`. Exit status: 0 done, 1 failed, 2 wrong use (with a hint on
standard error). Messages go to standard error, results to standard output, so
`almanac list todos --json | jq …` works.

## Examples

```sh
almanac add todo "Renew passport" --due 2027-01-15 --priority 2
echo "Ideas for the garden" | almanac add memo
almanac search plumber
almanac backup && almanac sync ~/Almanac --dry-run
almanac transcribe --all && almanac text "Standup notes"
```
