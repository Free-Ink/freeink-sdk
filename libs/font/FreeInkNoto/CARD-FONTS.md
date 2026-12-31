# Regional .inkfont files

An SDK application can link the built-in fonts without a filesystem. For a
removable card, version 4 packages a regional component bank in a file. It can
also carry a family of up to four ordinary faces and optional companion faces.
The compiler runs on the host. The device can keep the indexes in memory and read
individual blocks and contours from the card.

The [web converter](https://font.ink/convert/) writes a single TrueType face
as a version 3 `.inkfont`. The [downloadable outline families](https://font.ink/#outlines)
use version 4. The `HanCard.h` loader below expects version 4. To add the
regional bank to a converted face, pass its version 3 file to `--family`.

The neural reader uses optional `.inkpack` families trained from the original
TTF or OTF faces with the [standalone CLI](https://github.com/Free-Ink/FreeInkType/blob/main/docs/reader.md#train-a-family).
Changing the extension does not convert between formats.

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
| `FreeInkSerif.inkfont` | 7,319,712 | 42,072 visible characters, including all 11,172 modern Hangul syllables, ten Indic scripts and other companion faces |

The FreeInk Han file used 89% less space than the 3,553,268-byte TrueType
subset covering the same 10,891 character codes. The regional bank uses
lossy compression. See the [comparison and method](https://font.ink/#han-formats).

The generator counts 42,788 encoded values in Serif. The reader also handles
the ideographic space (U+3000) and Hangul filler (U+3164), so 42,790 values
resolve. Excluding 688 private or control codes and 30 glyphs with no ink
at 29 px in the regular face leaves 42,072 visible characters.

## Read a file

The full Serif example uses five independently addressable spans. Each one
is at most 128 KiB. Keep the spans mapped while the family is open.
The sizes are for the catalog above and can change when a font changes.

| Span | Bytes |
| --- | ---: |
| Primary family | 62,032 |
| Han components and frequent contours | 131,016 |
| Han contour locations | 48,840 |
| Ordinary companion indexes | 93,232 |
| Hangul components, offsets and frequent contours | 130,987 |
| **Total** | **466,107** |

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
5. `noto/InkCompanions.h` reads the optional `IKX2` directory. It provides
   ordinary faces, layout table locations and a separate Korean bank. The
   application owns shaping, bidirectional layout and line breaking.

### Stream a large collection

`HNC1` stores every contour in the index. `HNS2` stores frequent contours
there and keeps the rest on the card. Use `DisplayIndex::open` with a null
payload and an index loader. Pass a `CurveReader` to `decode`. Both callbacks
take **absolute file offsets**. A contour occupies at most 512 bytes and
stays valid until the next read. Reserve a different buffer for the current
character block. Checking coverage and measuring a character need no reads.

The 44-byte `HNS2` header extends the compact header with a checksum at byte
40. A zero checksum means that the contour locations follow the page
masks in the index. Otherwise the checksum covers a separate span at the
next eight-byte boundary after the character blocks and four padding bytes
in the payload. The remaining index space holds whole contours. The payload
holds the rest in offset order.

Each group of eight contours has a 12-byte location record. The first three
bytes give the starting offset in the combined contour stream. The next
byte holds the high bit of each length minus one, starting at bit zero.
The final eight bytes hold the corresponding low bytes. Unused fields
in the last group are zero. Sum at most seven lengths to locate a contour.

The 16-byte `IKX2` header starts at the next eight-byte boundary after the
regional payload. Byte 4 holds the checksum over the count at byte 8, the
index checksum at byte 12 and the 40-byte rows. The ordinary companion
indexes follow the directory in row order as one checksummed span. Each is
padded to eight bytes. Records, shaping data and regional banks follow in
row order. Supply the same loader to `Companions::open`. Load a script's
shaping data when text in that script needs it.

Use a separate workspace for each concurrent operation or serialize access.
An index checksum validates the index only. A mapped host can verify the
whole payload on open. A streaming application should verify the transfer
and handle short reads or invalid records during drawing.

Run the SDK's FreeInkNoto and FreeInkType host suites from the repository root.

```sh
uv run --no-project --with fonttools python tools/test/run.py FreeInkNoto FreeInkType --require-all
```
