# coil
Coil C++ UI library source code

## Licence
Coil is released under the MIT licence (see [LICENSE](LICENSE)).

## Third-party notices
Programs that link `coil::text_freetype` include the following, and must carry these notices:

- **Inter** (the bundled default font, `backends/text_freetype/fonts/Inter-Regular.ttf`):
  Copyright (c) 2016 The Inter Project Authors, licensed under the SIL Open Font License 1.1. The full
  text is in [`backends/text_freetype/fonts/OFL.txt`](backends/text_freetype/fonts/OFL.txt), and
  `coil::text_freetype::defaultFontLicense()` returns it at run time, for example for an About box.
- **FreeType**: portions of this software are copyright © The FreeType Project
  (https://freetype.org). All rights reserved. Used under the FreeType License (FTL).
- **HarfBuzz**: copyright © the HarfBuzz authors, used under the "Old MIT" licence
  (https://github.com/harfbuzz/harfbuzz/blob/main/COPYING).
