# Skins

A skin sets the colours, three sizes and (for the pixel style) the mark of BurnDot's floating ball,
its card and its own windows on Windows. BurnDot has two built-in skins, BITE (the default) and Pixel.
You can add your own as a small JSON file. This document describes where the file goes, what it may
contain, and what BurnDot checks.

## A skin is data only

A skin file holds colours, whole numbers, a name and an on/off pattern of cells. It holds no code, no
script, no image, no font and no address. BurnDot reads it from your data folder and nowhere else: it
never downloads a skin, never writes into the `skins` folder and never creates it.

## Where skins go

```text
<data folder>/
  skins/
    coal/
      skin.json
    paper/
      skin.json
```

- The data folder is the one chosen in Settings (or `burndot-data` beside the program in portable
  mode). With no data folder there are no local skins.
- Create the `skins` folder yourself. Each skin is a folder directly in it, named by the skin's id,
  with one file named `skin.json`.
- An id is 1 to 32 characters of `a`-`z`, `0`-`9`, `-` and `_`. Lower case only, so that one id
  names one folder on file systems that ignore case. The Windows device names `con`, `prn`, `aux`,
  `nul`, `com0`-`com9` and `lpt0`-`lpt9` are not ids. A folder with any other name (`Coal`, `my skin`,
  `coal.v2`) is skipped and not listed.
- Files directly in `skins` are ignored.
- BurnDot looks at no more than the first 128 entries in `skins` (files and folders alike), in the
  order the file system lists them. A skin that is already chosen is still loaded by its id.

Then click the skin's tile in Settings → Ball & appearance; it applies at once. The tiles show BITE,
Pixel, then each local skin. A tile shows the skin's name, and under it a note: "Built in" for BITE
and Pixel, the folder (for example `skins/coal`) for a local skin, so a local skin cannot pass for a
built-in one. The choice is saved in `settings.json` as
`"skin": "local:coal"`. The built-in ids `bite` and `pixel` are reserved: a folder named `skins/pixel`
is the local skin `local:pixel`, never the built-in Pixel.

### When the file is read

BurnDot has no file watcher and no timer for skins. It reads `skin.json`:

- when it starts, for the chosen skin;
- when Settings builds its Ball & appearance page, for every listed skin (at most 128 files of at
  most 32 KiB), to show each skin's name, a preview and whether it loads;
- whenever you click a tile or change any other setting in Settings, for the chosen skin.

After editing a skin, click its tile again (or restart BurnDot) to see the change.

### When a skin does not load

BurnDot then shows BITE, and keeps your choice. In Settings → Ball & appearance the skin's tile says
why, and when it is the chosen skin, two lines under the tiles name the skin, the reason and the
field, and say that BITE is shown instead, for example:

```text
Skin "coal" was not loaded: dark.inkMuted on dark.surface has contrast 3.1, needs 4.5
```

Fix the file and click its tile again. A chosen skin whose folder has gone keeps its
tile, marked "Folder not found", so opening Settings never changes the choice by itself.

### How the file is opened

BurnDot opens `skins`, then the skin's folder, then `skin.json`, one at a time, and refuses:

- any of the three that is a symbolic link, a junction or another reparse point (the data folder
  itself may be a link: you chose it). Some synced folders store files as reparse points; a skin in
  such a folder may be refused;
- a `skins` or skin folder that is not a folder, and a `skin.json` that is not a regular file;
- a `skin.json` with more than one hard link;
- a `skin.json` larger than 32 KiB (32768 bytes).

## Format, version 1

The example skin, the built-in Pixel skin written as a file, is
[`docs/examples/skins/pixel/skin.json`](examples/skins/pixel/skin.json). Copy its folder into your
`skins` folder, rename the folder, and change what you like. A shorter skin:

```json
{
  "skinFormat": 1,
  "name": "Coal",
  "style": "pixel",
  "dark":  { "surface": "#202522", "accent": "#FFA667", "source": { "claude": "#DB9875" } },
  "light": { "surface": "#F5F2E8", "accent": "#944019", "ballRim": "#8C8778" },
  "metrics": { "cardRadius": 2, "controlRadius": 0, "ballRimWidth": 2 },
  "mark": { "mask": ["..###...", ".####...", "#####..#", "########",
                     "########", "########", ".######.", "..####.."] }
}
```

### The text

- At most 32768 bytes. One leading UTF-8 byte order mark is skipped (Notepad may write one); the rest
  is valid UTF-8, and so is every string and key after its escapes are decoded.
- Strict JSON: no comments, no trailing commas, no `NaN` or `Infinity`, no number too large for a
  double, nothing but whitespace after the document. The root is an object.
- Objects and arrays nest at most 8 deep, the root object being depth 1.
- No object has the same key twice.
- Keys this format does not know are ignored at every level, so a later version can add fields. They
  still count for the size, depth, duplicate-key and UTF-8 rules.

### Keys

| Key | Required | Value |
| --- | --- | --- |
| `skinFormat` | yes | The JSON integer `1`. `2`, `"1"` and `1.0` are not format 1. |
| `name` | no | The name shown in Settings. Leading and trailing spaces are trimmed; at most 40 characters; no control characters, line or paragraph separators, or bidirectional controls. Empty or missing: the list shows the folder only. |
| `style` | no | `"smooth"` (the default) or `"pixel"`. Pixel draws the ball and the card's shapes from square cells of 2 DIPs on whole screen pixels, without smoothing: notched outlines one cell thick, stepped corners, a hard shadow without blur and chunky icons. The Settings window keeps thin square outlines. The card's and the ball's text is drawn in pixel letters on whole screen pixels: Latin letters, digits and signs from BurnDot's own glyphs, Chinese from the bitmaps built into SimSun. A text with a character neither has, or any text when SimSun is missing, is drawn in the system font whole. The Settings window draws its text in pixel letters too, the same way. |
| `dark` | no | The colours used with the dark theme: an object with the colour keys below. |
| `light` | no | The colours used with the light theme: the same keys. |
| `metrics` | no | An object with the sizes below. |
| `mark` | no | An object with `mask`, below. |

A colour is a string of exactly `#RRGGBB`: six hexadecimal digits in either case. No alpha, no
short form, no names.

| Colour key | Used for | Default, dark | Default, light |
| --- | --- | --- | --- |
| `surface` | Card, dialog and ball background; text on a selected control | `#191B1D` | `#F8F8F7` |
| `surfaceRaised` | Edit, list and static fields; notices | `#24272A` | `#FFFFFF` |
| `border` | Card outline, control outlines, tracks, separators | `#42464A` | `#D1D3D4` |
| `ink` | Primary text | `#F4F4F2` | `#202224` |
| `inkMuted` | Secondary text | `#A8A8A8` | `#545454` |
| `accent` | Selected controls, links, progress, the mark | `#F09662` | `#974419` |
| `focus` | Keyboard focus ring | `#F4F4F2` | `#202224` |
| `chartBar` | Bars in the daily chart | `#5A5E63` | `#BFC3C7` |
| `success` | Healthy scan | `#70C59A` | `#236644` |
| `warning` | Partial data, unknown price | `#EDBD65` | `#805500` |
| `error` | Failed scan | `#FF938C` | `#A32F31` |
| `ballRim` | The outline around the ball | `#42464A` | `#8A8D90` |
| `source.claude` | Claude Code | `#DB9875` | `#A45431` |
| `source.codex` | Codex | `#65BBA4` | `#297864` |
| `source.grok` | Grok Build | `#A49CDD` | `#6858A3` |
| `source.pi` | Pi | `#75B9D9` | `#35718C` |
| `source.dsh` | DeepSeek Harness | `#D397B5` | `#965476` |
| `source.antigravity` | Google Antigravity | `#A9C46C` | `#56702A` |
| `source.gemini` | Gemini CLI | `#8FA8F0` | `#3D5BB5` |
| `source.copilot` | Copilot CLI | `#C98AE6` | `#8B3DAE` |
| `source.hermes` | Hermes Agent | `#D8B36A` | `#7A5A12` |
| `source.qwen` | Qwen Code | `#7FC77A` | `#2F7A3A` |
| `source.kimi` | Kimi | `#EE6F84` | `#A82A45` |
| `source.amp` | Amp | `#DB7BDB` | `#962E96` |
| `source.droid` | Droid | `#DCD35A` | `#6B6413` |
| `source.codebuff` | Codebuff | `#5ED0E0` | `#16707C` |
| `source.cline` | Cline | `#4FD08C` | `#1B7046` |
| `source.goose` | Goose | `#C8E04A` | `#5A6B00` |
| `source.opencode` | OpenCode | `#A8B8C8` | `#4A5A6A` |
| `source.kilo` | Kilo | `#F2A65A` | `#8A4A10` |
| `source.zcode` | ZCode | `#7FA0FF` | `#2A4BB0` |
| `source.openclaw` | OpenClaw | `#FF8A70` | `#B03A20` |
| `source.omp` | oh-my-pi | `#8870EA` | `#3216A0` |
| `source.devin` | Devin | `#B47800` | `#B9730F` |
| `source.mux` | Mux | `#F53D3D` | `#7E0707` |
| `source.zed` | Zed | `#E8E8E8` | `#2B2B2B` |
| `source.forge` | Forge | `#62F53D` | `#269B08` |
| `source.vibe` | Mistral Vibe | `#F53D9F` | `#7E0746` |
| `source.minimax` | MiniMax Code | `#DE4E5A` | `#720024` |

The source colours are written inside a `source` object: `"source": { "claude": "#DB9875" }`.

The built-in skins no longer use these source defaults: since #285 they share a palette picked so that any
two sources stay apart in lightness as well as hue, also with red-green colour blindness (see
`docs/examples/skins/pixel/skin.json` for its values). A skin file that leaves a source out still gets the
default above. To use the built-in colours, copy the `source` objects from that example.

| Metric | Range | Default | Size of |
| --- | --- | --- | --- |
| `cardRadius` | 0 to 16 | 8 | The card's corners and its shadow |
| `controlRadius` | 0 to 8 | 4 | Buttons, pills and segments |
| `ballRimWidth` | 1 to 3 | 1 | The outline around the ball |

Metrics are JSON integers in DIPs (1/96 inch): `2.0`, `2.5` and `"2"` are the wrong type. A value out
of range is rejected, not clamped.

With `"style": "pixel"` the shapes are drawn on 2 DIP cells, so `cardRadius` is the number of cell
steps cut from each corner of the card (and its shadow), `controlRadius` is not used (controls have
one-cell notches), and `ballRimWidth` is rounded to whole cells, at least one: 1 or 2 DIPs give a
one-cell rim, 3 a two-cell rim.

`mark.mask` is an array of 8 strings of 8 cells, or 16 strings of 16 cells: `#` is on, `.` is off,
and at least one cell is on. It is drawn in the accent colour where the BITE mark would be, on the
ball and in the card's header, about 16 DIPs across, and only with `"style": "pixel"`. Without a mask
(or with the smooth style) the BITE mark is drawn.

### Defaults

Every key left out takes the value in the tables above: BITE as it was when format 1 was defined.
These defaults are frozen. A later change to the built-in BITE skin does not change what an existing
skin file means.

Source colours for sources added after format 1 (`source.gemini` and later) have a default too. A
skin file written before a source existed could not choose its colour, so when the file leaves such a
colour out and the default fails the source contrast rule below on the file's `surface`, that colour
becomes the file's `inkMuted` instead, and the skin still loads. A colour the file sets is checked as
usual.

### Contrast rules

After defaults are filled in, both palettes are checked. A skin that fails one rule is rejected as a
whole, and the message names both colours and the ratio. Ratios are WCAG 2 contrast ratios.

| Colour | Against | Palettes | At least |
| --- | --- | --- | --- |
| `ink` | `surface`, `surfaceRaised` | both | 4.5 |
| `inkMuted` | `surface`, `surfaceRaised` | both | 4.5 |
| `surface` | `accent` (text on a selected control) | both | 4.5 |
| `error`, `warning`, `success` | `surface`, `surfaceRaised` | both | 4.5 |
| `focus` | `surface`, `surfaceRaised` | both | 3 |
| each `source.*` colour | `surface` | both | 3 |
| `ballRim` | `surface` | light | 3 |
| `ballRim` | white, `#FFFFFF` (a light desktop) | light | 3 |

`border`, `chartBar` and the dark `ballRim` are not checked: the built-in skins keep them quiet on
purpose, and they never carry meaning alone.

## What a skin cannot change

- Text: every word comes from BurnDot's string table, in English or Chinese. The style may change how
  text is drawn, never what it says.
- Fonts, layout, and sizes other than the three metrics; the style picks system or pixel letters.
- The icons (except the mark, in the pixel style), the program icon and the tray icon, which stay BITE.
- Windows high contrast: while it is on, the system colours replace the skin's colours, as with the
  built-in skins.

## Error messages

The line in Settings reads `Skin "<id>" was not loaded: <reason>`. The reasons, where `<path>` is
`skins`, `skins/<id>` or `skins/<id>/skin.json` and `<field>` is a dotted path such as `dark.inkMuted`,
`metrics.cardRadius` or `mark.mask[3]`:

| Reason | Means |
| --- | --- |
| `<path> was not found` | The folder or the file does not exist. |
| `<path> is not a folder` | `skins` or the skin's folder is a file. |
| `<path> is not a regular file` | `skin.json` is a folder, a device or a pipe. |
| `<path> is a link or junction, which BurnDot does not follow` | See "How the file is opened". |
| `<path> has more than one hard link` | Copy the file instead of linking it. |
| `<path> is larger than 32 KiB` | |
| `<path> could not be read` | Permissions, another program holding it, or a disk error. |
| `<path> is not inside the data folder` | It was moved while BurnDot opened it. Pick the skin again. |
| `no data folder is selected` | Choose a data folder in Settings. |
| `the text is not valid UTF-8` / `<field> is not valid UTF-8` | Save the file as UTF-8. |
| `not valid JSON at byte <n>` | Byte offsets count from the start of the file, a byte order mark included; the first byte is 0. |
| `extra text after the JSON at byte <n>` | |
| `comments are not allowed (byte <n>)` | |
| `NaN, Infinity or a number too large at byte <n>` | |
| `the file is not a JSON object` | |
| `<field> is nested more than 8 levels deep` | |
| `<field> appears twice` | |
| `<field> has the wrong type` | For example a number where a colour string belongs. |
| `skinFormat is missing` / `skinFormat must be 1` | |
| `style must be "smooth" or "pixel"` | |
| `<field> is not a #RRGGBB colour` | |
| `<field> must be from <min> to <max>` | A metric out of range. |
| `<field> must be 8 rows of 8 cells or 16 rows of 16` | |
| `<field> may hold only # and .` | |
| `<field> holds a line break` | |
| `<field> has no cell turned on` | |
| `name is longer than 40 characters or holds a control character` | |
| `<field> on <other> has contrast <x>, needs <y>` | A contrast rule failed. `<x>` is cut, not rounded, to two decimals. |

## Compatibility

`"skinFormat": 1` is a promise from the release that first reads skin files on: a file that loads as
format 1 keeps loading in later releases, and its keys and the defaults keep their meaning. Later
releases may add keys (older ones ignore them) or a format 2, but do not change format 1.
