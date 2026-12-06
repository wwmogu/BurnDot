# Third-party notices

BurnDot itself is MIT licensed (see `LICENSE`). It includes or embeds the
third-party material below. Each section gives what the material is, where it
comes from, and its license text. This file is shipped in every release zip.

## 1. yyjson 0.12.0

- What: a JSON parser, vendored as source in `third_party/yyjson`.
- Source: https://github.com/ibireme/yyjson
- License: MIT.

```text
MIT License

Copyright (c) 2020 YaoYuan <ibireme@gmail.com>

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## 2. Zstandard (zstd) 1.5.6

- What: the zstd library (`lib/common`, `lib/compress`, `lib/decompress` and the two
  public headers only), vendored unmodified in `third_party/zstd`. The programs use
  the decompressor to read `.zst` Codex logs; the compressor is built for tests only.
- Source: https://github.com/facebook/zstd
- License: zstd is dual-licensed BSD or GPLv2. BurnDot uses the **BSD**
  option only. The GPLv2 option is not used and does not apply to BurnDot.

```text
BSD License

For Zstandard software

Copyright (c) Meta Platforms, Inc. and affiliates. All rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

 * Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.

 * Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

 * Neither the name Facebook, nor Meta, nor the names of its contributors may
   be used to endorse or promote products derived from this software without
   specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

## 3. SQLite 3.54.1

- What: the SQLite amalgamation (`sqlite3.c`, `sqlite3.h`), vendored as source in `third_party/sqlite`.
  BurnDot uses it only to read, read-only, the usage databases that some agents keep.
- Source: https://sqlite.org/ (source id `2026-10-16 14:45:20 555e07ef33f69a0957d24d8e555b702464a131d6f1607f4c3c1e4551e8e6ca76`)
- License: public domain. SQLite needs no license; its authors ask for none. The header of
  `sqlite3.c` says:

```text
The author disclaims copyright to this source code.  In place of
a legal notice, here is a blessing:

   May you do good and not evil.
   May you find forgiveness for yourself and forgive others.
   May you share freely, never taking more than you give.
```

## 4. Model price table (LiteLLM)

- What: `data/model_prices.json` is a subset of LiteLLM's
  `model_prices_and_context_window.json`, plus a few bare model-id aliases copied
  from rows already in that file. Non-token fields are dropped. It is embedded in
  the executables as the offline default.
- Source: https://github.com/BerriAI/litellm, file
  `model_prices_and_context_window.json` (retrieved 2026-12-01).
- License: MIT, Copyright (c) 2023 Berri AI. LiteLLM's license says content under
  its `litellm/enterprise/` directory is licensed separately; BurnDot uses
  nothing from that directory. A price update you request (`--update-prices` or
  Settings, Update prices) downloads the full public file from
  `raw.githubusercontent.com` into the folder you chose, under the same license.

```text
MIT License

Copyright (c) 2023 Berri AI

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## 5. Time zone data (IANA tz database)

- What: `data/tzdata.bin` is a transition table generated by
  `scripts/build_tzdata.py` from IANA tz database release 2026e, as packaged by
  Ubuntu 24.04 (`tzdata 2026e-0ubuntu0.24.04.1`).
- Source: https://www.iana.org/time-zones
- License: the IANA tz database is in the public domain. No license text is
  required. The program embeds the table and does not download time zone data.

## 6. DeepSeek prices

- What: the DeepSeek Harness price rows in `src/pricing.cpp` (peak rates; off-peak
  is half), retrieved 2026-12-01.
- Source: https://api-docs.deepseek.com/quick_start/pricing/
- License: these are published price figures, copied as facts. No license text was
  found or obtained for them, and none is claimed. Prices change; the figures in
  BurnDot are estimates and may differ from your bill.

## 7. Chinese public holidays, 2026 and 2027

- What: the holiday and make-up dates used by the "Exclude Chinese public
  holidays from peak" option (`src/cn_holidays.inc`).
- Source: the State Council notices
  国务院办公厅关于2026年部分节假日安排的通知 (国办发明电〔2025〕7号, 4 November 2025) and
  国务院办公厅关于2027年部分节假日安排的通知 (国办发明电〔2026〕10号, 5 November 2026),
  taken in machine-readable form from holiday-cn,
  https://github.com/NateScarlet/holiday-cn (MIT License, Copyright (c) NateScarlet).
- License: the dates are facts from those notices. `scripts/refresh_holidays.py`
  downloads the holiday-cn JSON when a maintainer runs it; the program itself
  does not download them.

## 8. Behavioral reference: ccusage (not included)

BurnDot is a clean-room C++ program. It does not copy the Rust source of
ccusage (https://github.com/ccusage/ccusage, MIT). ccusage was used as a public
reference for behavior and for the shape of its JSON reports. No ccusage source
file or fixture is included.

## Not bundled

No fonts or third-party images are bundled. The application icon
(`ui/burndot.ico`, `assets/burndot.svg`, `assets/burndot.png`) is original to
this project and is covered by the project license. The window uses fonts that
ship with Windows (Segoe UI, and Microsoft YaHei UI for Chinese).
