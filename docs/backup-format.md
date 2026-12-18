# Encrypted backups (`.almanac-backup`)

File ▸ Encrypt Backups… makes each backup one file, `<yyyy-MM-dd HH.mm.ss>.almanac-backup`, in the
backup folder, instead of a plain folder. Code: `src/cryptbackup.cpp`; the cryptography is the
device's own (`os/crypto.c`: PBKDF2-HMAC-SHA-256, AES-256-GCM; `os/x25519.c`).

## Keys

- Turning encryption on makes an X25519 key pair. The public key is kept in the settings
  (`backup/public`); the private key is kept only **locked**: AES-256-GCM under a key from
  PBKDF2-HMAC-SHA-256 (600,000 rounds, 16-byte salt) of the password, with the AAD
  `almanac-backup-key` (`backup/key`, the JSON object below).
- Making a backup needs no password: a fresh X25519 key and the public key give a shared secret,
  and the file key is HMAC-SHA-256(shared, `"almanac-backup"` ‖ ephemeral public ‖ public).
- Every backup carries the locked private key, so it opens anywhere with the password it was made
  under. Changing the password locks the same private key again for later backups.
- Turning encryption off forgets the key on this computer; the files still open with their password.

## File

```
"ALMBAK01"                     8 bytes
header length                  u32, little-endian (at most 16 KB)
header                         JSON (below)
pieces                         until one marked last
```

Header:

```json
{"almanacBackup": 1, "encrypted": 1, "made": "2026-12-18T13:00:00Z", "files": 42, "bytes": 123456,
 "cipher": "aes-256-gcm", "public": "<32 bytes hex>", "ephemeral": "<32 bytes hex>",
 "nonce": "<8 bytes hex>",
 "key": {"kdf": "pbkdf2-sha256", "iterations": 600000, "salt": "<16 hex>", "keyIv": "<12 hex>",
         "lockedKey": "<48 hex: key + tag>"}}
```

Each piece is `u32 length` (at most 1 MiB), `u8 last` (0 or 1), the ciphertext and a 16-byte tag.
Its IV is the header's 8-byte nonce followed by the piece's number (u32, big-endian, from 0); its
AAD is SHA-256 of everything before the pieces (magic, length, header) followed by the `last` byte.
So the header cannot be changed, pieces cannot be moved, and the file cannot be cut short (the last
piece must be marked, and nothing may follow it).

The plain stream the pieces carry is a list of entries, then `E`:

- `D` u16 length, path: a folder, `PDA/...`
- `F` u16 length, path, i64 modification time (ms since 1970), i64 size, the bytes: a file

Paths are UTF-8 with `/`, start with `PDA/`, and may not hold `..`, `.`, empty parts, `\` or `:`.
Restoring writes into the card's `PDA.restoring` and swaps it in only when the whole file checked
out, so a wrong password, a changed byte or a cut file leaves the card as it was.

What Changed… compares plain backups only.
