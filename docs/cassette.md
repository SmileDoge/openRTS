# Registration cassette (.kr)

The cassette is the locomotive's black box: while a safety device is on,
the recorder appends the trip's channels, discrete events, control
actions, signals and track data to a binary file. This document is the
format contract between the game's recorder and the ТЧМИ decoder. The
implementation lives in `include/openrts/formats/cassette.hpp` and
`formats/src/cassette.cpp`; the cryptography is in
`include/openrts/core/crypto.hpp`.

## File name and place

`<date>_<series>-<number>.kr`, date `YYYY-MM-DD`, for example
`2026-08-19_ВЛ10-1234.kr`. The series and number are the locomotive's own
properties. The recorder writes under the game's user data directory in
`Cassettes/` and creates it if needed. `cassette_file_name()` builds the
name; characters Windows forbids in a file name become underscores.

## Versions

The writer emits version 2. The reader accepts version 1, the layout the
prototype decoder and `make_test_cassette.py` in Downloads used, so
existing files stay readable. A version 2 file is self-describing:
channels and actions are in the session block, not hard-coded in the
decoder.

All integers are little-endian. A string is a `u16` byte length followed
by UTF-8 bytes. `f32` and `f64` are IEEE-754 bit patterns. Times are
seconds from the session start; absolute times are Unix milliseconds.

## Header

Version 2 (24 bytes):

```
u8   magic[16]        "RRS-KR-CASSETTE\0"
u16  version          2
u8   ciphertext_flag  0 open, 1 encrypted
u8   key_id           the key's id (0 for the legacy key)
u32  header_crc       CRC32 of the first 20 bytes
```

Version 1 (23 bytes) is the same without `key_id`; its CRC covers the
first 19 bytes.

## Blocks

Version 2:

```
u32  id
u32  flags            bit 0: plaintext (the bootstrap only)
u32  length           stored bytes
u8   stored[length]   encrypted or plaintext payload
u32  block_crc        CRC32 of id, flags, length and stored
```

Version 1 has no `flags`; block 0 is plaintext, every other block is
encrypted, and the CRC covers `id`, `length` and `stored`.

Blocks may repeat. The physical order is the recorder's flush order; the
logical sections are the ids below.

| id | block | payload |
|---:|---|---|
| 0 | bootstrap | `str serial` |
| 1 | session | metadata and channel descriptors (below) |
| 4 | session end | `i64 end_ms`, `f64 distance_m`, `f64 duration_s`, `f64 max_speed_kmh`, `u8 complete` |
| 5 | analog chunk | `u16 channel_id`, `f64 t0`, `f64 dt`, `u32 count`, `u8 codec` (0: delta varint), `count` values |
| 6 | discrete chunk | `u32 count`, then per event `f64 t`, `u32 mask[words]` |
| 7 | button log | `u32 count`, then per event `f64 t`, `f64 coordinate_m`, `f32 speed_kmh`, `u16 action_id`, `i32 previous`, `i32 next`, `f32 duration_s`, `u8 source`, `str parameter` |
| 8 | path | `u32 count`, then per record `f64 t`, `f64 coordinate_m`, `f32 gradient_permille`, `f32 curvature_radius_m`, `f32 speed_limit_kmh`, `u8 flags` |
| 9 | integrity | `u8 hash_alg` (1: SHA-256), `u8 sig_alg` (1: HMAC-SHA-256), `u16 key_id`, `u8 master[32]`, `u8 fingerprint[8]`, `u8 signature[32]`, `u64 signed_size` |
| 10 | signals | `u32 count`, then per record `f64 t`, `f64 coordinate_m`, `u8 aspect`, `u16 frequency_hz`, `f32 distance_m`, `f32 permitted_kmh`, `u32 warning_number`, `u8 kind` |
| 11 | diagnostics | `u32 count`, then per record `f64 t`, `f64 coordinate_m`, `u32 code`, `str device`, `str text` |
| 12 | restrictions | `u32 count`, then per record `f64 start_m`, `f64 end_m`, `f32 speed_kmh`, `str number`, `u8 kind` |
| 13 | stations | `u32 count`, then per record `f64 coordinate_m`, `str name`, `u8 stop` |

`words` for a discrete event is `ceil(discrete_channel_count / 32)`; bit
`i` of the first word is channel `i`, and so on. The recorder writes an
event only when a bit changes, so the stream is edges, not samples.

`source` of a button event is 0 player, 1 automation, 2 multiplayer,
3 server. A button's `name` is not repeated in every event: version 2
resolves `action_id` through the session's action table. Version 1
events carry `str name` and `str parameter`; `previous` and `next` are
`u8` there.

### Session payload, version 2

```
str serial
str locomotive_series
str locomotive_number
str locomotive_section
str depot_number
str driver_tab
str driver_name
str assistant_tab
str assistant_name
str train_number
str route_start
str route_end
str route_name
str category
f64 train_mass_t
u32 car_count
u32 axle_count
f64 conventional_wagons
i64 record_start_unix_ms
i64 record_end_unix_ms
f64 total_distance_m
f64 total_duration_s
f64 max_speed_kmh
u8  tskbm_present
u8  saut_present
u16 analog_count
    per channel: u16 id, str name, str unit, f32 min, f32 max,
                 f32 sample_rate_hz, f32 quantum
u16 discrete_count
    per channel: u16 id, str name
u16 action_count
    per action: u16 id, str name, str parameter_kind
str recorder_version
```

The initial session block has the trip's start data; block 4 carries the
final totals. The reader merges block 4 over the session.

### Analog coding

`value_int = round(value / quantum)`. The first value of a chunk is its
absolute `value_int` (delta from zero); the following values are
`value_int[i] - value_int[i-1]`, each zigzag-encoded and written as a
base-128 varint. A decoder starts with `accumulated = 0`, adds every
decoded delta, and multiplies by `quantum`. The quantum comes from the
session descriptor; version 1 fixed it at 0.01.

One chunk is one flush of one channel. `dt` is the sample interval in
seconds; a decoder that finds `dt = 0` may fall back to
`1 / sample_rate_hz`.

### Session payload, version 1

```
str serial
str locomotive (series and number together)
str start (human-readable)
f64 mass_t
f64 axles
u16 analog_count
    per channel: u16 id, str name, str unit, f32 min, f32 max, f32 rate
u16 discrete_count
    per channel: str name
str train_number
str driver_tab
str category
str locomotive_number
f64 conventional_wagons
```

The version 1 analog chunk is `u16 channel_id`, `f32 t0`, `u32 count`,
then the deltas; its interval is `1 / rate` and its quantum is 0.01. The
discrete event is `f32 t`, `u32 mask` (19 channels fit one word). The
button event is `f64 t`, `f64 coordinate`, `f32 speed`, `u16 action_id`,
`str name`, `str parameter`, `u8 previous`, `u8 next`, `f32 duration`.
The path record has no flags. The signal record is `f32 t`,
`f64 coordinate`, `u8 aspect`, `u32 distance`, `u8 kind`. The integrity
payload is `master[32]`, `fingerprint[8]`, `signature[32]`.

## Encryption and integrity

`session_key = SHA-256(master_key || serial)`. The session key is never
stored in the file.

A block's IV is `SHA-256(serial || u64le(block_offset))[0..16]`, where
`block_offset` is the file position of the block's `id`. AES-256-CBC
uses PKCS#7 padding. The bootstrap block is always plaintext so a reader
can learn the serial and derive the key; every other block is encrypted.

Before the integrity block the writer hashes every byte written so far;
that SHA-256 is the master hash. The integrity block carries it, the
first 8 bytes of `SHA-256(session_key)` as a key fingerprint, the
signature, and the file size before the integrity block.

* Version 2 signature: `HMAC-SHA-256(session_key, master_hash || "RRS-KR-SIG-V2")`.
* Version 1 signature: `SHA-256(master_key || master_hash || "RRS-KR-SIG")`.

The footer is `"KR-END\0\0"` followed by CRC32 of every byte up to and
including the marker. A file without the footer is a valid prefix from a
crash and reads as incomplete.

A reader verifies, in order: the header CRC, the bootstrap, every block
CRC, decryption, the master hash, the fingerprint, the signature and the
footer. A damaged block is reported and skipped when
`continue_on_error` is set; the rest of the trip stays readable. The
`complete` flag is true only when all checks passed and the session end
block says the recording was closed.

## Keys

No key is compiled into `openrts_core` or the cassette code. The game's
recorder receives a `CassetteKey` from its configuration; the server
keeps its key in its environment. The `openrts-cassette-dump` tool reads
`OPENRTS_CASSETTE_KEY`. The viewer reads `OPENRTS_CASSETTE_KEY` first and,
when it is not set, the first line of `cassette.key` in the user data
directory (`%LOCALAPPDATA%\openRTS\cassette.key` on Windows). The game
never writes that file, trims surrounding whitespace and a UTF-8 BOM, and
never logs the key. `CassetteWriter::open` refuses to create an
encrypted cassette without a key and never falls back to a development
key.

The key that the prototype `decode.html` and `make_test_cassette.py`
used is compromised: it was shipped in client JavaScript. It must not be
copied into this repository, and production cassettes must use a new key
id. A key id in the header lets a reader hold several keys during a
rotation.

This is a shared-secret format. A client that writes cassettes can be
reverse-engineered, so the HMAC proves that the writer knew the key, not
that a particular person wrote the file. The real trust boundary is the
server: it decrypts, verifies and can compare the cassette against its
own simulation. Do not describe the HMAC as a public-key signature.

## Recorder

`simulation::CassetteRecorder` (`include/openrts/simulation/cassette_recorder.hpp`)
is the simulation-side writer. It is handed a snapshot; it does not
measure physics itself, so there is no parallel measurement system.

- `start(path, config, session, key, error)` fills the session's channel
  and action tables if they are empty, creates the parent directory,
  refuses to overwrite an existing file, opens the
  `formats::CassetteWriter` and starts one worker thread. States:
  idle -> initializing -> recording.
- `advance(dt, snapshot)` samples the analog channels at their configured
  nominal rates from t = 0, records the first discrete mask and every
  edge, runs `ButtonPressLogger`, and records the path at
  `path_interval_s`. A long frame repeats the current value rather than
  skipping a sample.
- `observe_path`, `observe_signal`, `observe_restriction`,
  `observe_station` and `observe_diagnostic` append records the caller
  already has.
- Every `flush_interval_s` the recorder queues the buffered chunks and a
  flush task; the worker writes them and calls `CassetteWriter::flush`,
  so a crash keeps everything up to the last flush. The default is 5 s.
- `stop(final_session, error)` flushes, drains the queue, writes the
  session end, integrity and footer through `CassetteWriter::finish`,
  joins the worker and ends in completed.
- `abort()` stops without finalising; the file remains a readable prefix
  and reads as incomplete.
- `max_file_bytes` defaults to 50 MB. Reaching it is an error, not
  silent truncation.
- `config.enabled = false` makes `start` fail with a "disabled" error and
  creates no file.
- The worker queue is bounded (1024 tasks); a full queue or a write error
  puts the recorder in error.
- `state()`, `last_error()`, `bytes_written()`, `button_count()`,
  `sample_count()` and `session()` are safe to poll from the simulation
  thread.

The caller fills `CassetteSnapshot`: 17 analog values, a 20-bit discrete
mask, the button snapshot, the coordinate and the path data. The
TrainView integration is a separate step.

## Tool

```
openrts-cassette-dump <file.kr> [--key <hex> | OPENRTS_CASSETTE_KEY]
                     [--key-id N] [--allow-open] [--json] [--verify-only]
```

The tool prints metadata, channel tables, data counts and the integrity
report; `--json` is for scripts. It never prints the key. Exit code 0
means the cassette is complete and authentic; 1 means it was read but
damaged or unfinished; 2 means it could not be read.

## Tests

`tests/cassette_test.cpp` covers SHA-256, HMAC-SHA-256, the NIST
AES-256-CBC vector, a version 2 round trip, a wrong key, a missing key, a
damaged block, a truncated file, a crash prefix, an open cassette and a
version 1 fixture built to the prototype's framing. It uses random or
test-only keys; no production key is in the test or the repository.
