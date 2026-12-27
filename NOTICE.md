# Notice

## License Scope

The original code, build configuration, documentation, and modifications created for this PS Vita port are licensed under the **GNU General Public License v3.0** (see [`LICENSE`](LICENSE)).

## What Is Not Included / Trademarks

- **Animal Crossing: Wild World** and all associated game assets, text, audio, and ROM data belong to **Nintendo**. This repository and release VPK contain **no ROM data and no extracted game assets**. Playing requires your own legally obtained copy of the game.

## Credits

### PS Vita Port
- **[ayarmz](https://github.com/ayarmz/acww-Vita)** — PS Vita port, `vitaGL` 3D renderer backend, asynchronous 2D/audio/save runtime, Vita options menu, LiveArea packaging, multi-language integration, and v0.9 release preparation.

### Upstream Projects & References
- **[7ucina/acww-decomp](https://github.com/7ucina/acww-decomp)** (MIT License) — Full decompilation of *Animal Crossing: Wild World* and the native host runtime foundation.
- **[toomium/acww-port](https://github.com/toomium/acww-3ds)** (GPL-3.0 License) — Reference and base implementation for outdoor furniture (`Port_Ftr*`), multi-language architecture, and ported quality-of-life hooks.
- **[migueliranzo/acww-plus](https://github.com/migueliranzo/acww-plus)** (MIT License) — Original design and research for QoL features (outdoor furniture, tool tree-shaking, Nookington's solo unlock, Blathers bulk donations, Bell bag stacking, monkey villagers, bedroom look changer, transparent pattern ground alpha).

### Libraries & Toolchains
- **[vitaGL](https://github.com/Rinnegatamante/vitaGL)** (Rinnegatamante & contributors, LGPL-3.0 License) — Hardware OpenGL/GXM graphics backend for PS Vita.
- **[VitaSDK](https://vitasdk.org/)** — Open-source PS Vita toolchain and system headers/stubs.
- **vitashark**, **SceShaccCgExt**, **taiHEN**, and **math-neon** — Shader compilation, runtime utilities, and NEON math support linked via `vitaGL`/VitaSDK.
- **Howard Hinnant** — Proleptic Gregorian calendar conversion algorithms (`days_from_civil` / `civil_from_days`) in `modern/host/plat_vita.c` (Public Domain / MIT).

## Upstream MIT License Notices

### 7ucina/acww-decomp (MIT License)

> MIT License
>
> Copyright (c) 2025-2026 Lucina and the acww-decomp contributors
>
> Permission is hereby granted, free of charge, to any person obtaining a copy
> of this software and associated documentation files (the "Software"), to deal
> in the Software without restriction, including without limitation the rights
> to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
> copies of the Software, and to permit persons to whom the Software is
> furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all
> copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
> IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
> FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
> LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
> OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
> SOFTWARE.

### migueliranzo/acww-plus (MIT License)

> MIT License
>
> Copyright (c) 2026 migueliranzo
>
> Permission is hereby granted, free of charge, to any person obtaining a copy
> of this software and associated documentation files (the "Software"), to deal
> in the Software without restriction, including without limitation the rights
> to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
> copies of the Software, and to permit persons to whom the Software is
> furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all
> copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
> IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
> FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
> LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
> OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
> SOFTWARE.
