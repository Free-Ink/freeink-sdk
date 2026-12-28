# Regional .inkfont files

An SDK application can link the built-in fonts without a filesystem. For a
removable card, version 4 packages a regional component bank in a file. It can
also carry a family of up to four ordinary faces and optional companion faces.
The compiler runs on the host. The device only needs the indexes and a buffer
for the current block.

## Build from the SDK

Run these commands from `libs/font/FreeInkNoto` with Python 3.10 or newer.
The first command uses the checked-in Han data and only the standard library.

```sh
python3 -B tools/han_file.py FreeInkHan.inkfont --region sc
python3 -B tools/han_file.py Book.inkfont --family /path/to/Book-v3.inkfont --region jp
```

`--region` accepts `sc`, `tc` and `jp`. The reader can override the default for
each book without changing its text. A Han-only file includes kana and related
signs. To read mixed Latin and Japanese text, pass an ordinary version 3
family that covers the Latin text. The packer keeps its advances, styles and
layout tables. It can reuse identical outline records across styles.

For the three reference families, supply a local copy of
[the version 3 catalog](https://github.com/crosspoint-reader/crosspoint-fonts/releases/tag/sd-fonts-m1-ink3).
Put its `fonts.json`, `LICENSE` and `.inkfont` release files in one directory.
The build reads the files directly, checks each source it uses against the
catalog CRC and uses a C++20 compiler named `c++` for the large Serif and
Hangul banks. It also reads the SDK's own source fonts.

```sh
uv run --no-project --with fonttools --with numpy --with scipy --with uharfbuzz \
  python -B tools/edition.py ./out --catalog /path/to/catalog
```

Keep `Edition-LICENSE.txt` with the generated fonts. These sizes are for the
catalog above. The memory needed to open a file depends on its indexes and on
which tables the application maps.

| File | Bytes | Contents |
| --- | ---: | --- |
| `FreeInkHan.inkfont` | 394,830 | 10,891 keys with regional forms |
| `FreeInkSans.inkfont` | 1,135,382 | Same bank plus ordinary Sans faces |
| `FreeInkSerif.inkfont` | 7,375,808 | Larger regional bank, all 11,172 modern Hangul syllables, ten Indic scripts and other companion faces |

## Read a file

Include `noto/HanCard.h` and the FreeInkType headers. A file starts with
`INKFONT` and one format byte. Version `0x04` has no primary faces and requires
zero bytes in positions 8 through 115. Version `0x84` has a primary family.
Both use a little-endian 144-byte header. The entries at 116 and 128 store
the offset, size and FNV checksum of the regional index and payload. The word
at 140 gives the default form in its low byte and flags companions in bit 8.

1. Pass the header bytes and actual file length to `card::Header::open`.
   On a small device limit the index to `card::maxIndex` (128 KiB). Reject
   unsupported companions before allocating. The compact bank needs 120,490
   index bytes. The Sans primary faces share another 61,664 bytes.
   For a primary family, validate its face and layout spans with
   `card::PrimaryDirectory::valid`. Before replacing an installed file, check
   the final block of each ordinary face with `CardFace::lastBlockFits` and
   any companion directory with `card::Companions::validDirectory`. The latter
   needs at most 1,296 bytes. Opening each index still requires its checksum
   and a full record span check.
2. Keep the aligned index memory alive for the entire lifetime of the view.
   Open `card::Index` for a compact bank. Use `card::DisplayIndex` and
   `card::DisplayOutline` for the wider banks. On hosts that can map the
   whole file, `noto/InkFamily.h` provides `card::Family` instead. Keep both
   the bytes and the initialized objects at stable addresses.
3. Convert a code point with `card::keyFor`. For `card::blank(key)`, use
   `card::metrics` for the advance and skip drawing. U+3000 and U+3164
   have no stored outline. Check `has` before drawing an indexed glyph.
   `place` gives an offset **relative to the payload** and a length up to
   2,040 bytes. Read that block, select a form and call `decode`. The compact
   `card::draw` helper also rasterizes the block at 8–47 px.
4. Ordinary faces have `IKC1` indexes. Check `recordsFit` before reading their
   records. In a shared file an eight-byte `REF1` entry can point back to a
   complete earlier record. Resolve it once with `resolveReference`. A second
   reference is invalid.
5. `noto/InkCompanions.h` reads the optional `IKX1` directory. It provides
   ordinary faces, layout table locations and a separate Korean bank. The
   application owns shaping, bidirectional layout and line breaking.

Use a separate workspace for each concurrent operation or serialize access.
An index checksum validates the index only. A mapped host can verify the
whole payload on open. A streaming application should verify the transfer
and handle short reads or invalid records during drawing.

Run the SDK's FreeInkNoto and FreeInkType host suites from the repository root.

```sh
uv run --no-project --with fonttools python tools/test/run.py FreeInkNoto FreeInkType --require-all
```
