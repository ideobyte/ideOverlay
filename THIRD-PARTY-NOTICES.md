# Third-party notices

ideOverlay includes the following software. Each is used under its own license, shown
below.

| Component | Version | License | Where |
|---|---|---|---|
| [Dear ImGui](https://github.com/ocornut/imgui) | 1.93.1 | MIT | the settings drawer and the session summary |
| [PresentMon's PresentData](https://github.com/GameTechDev/PresentMon) | 2.6.1 | MIT | reading frame times from ETW |
| [PawnIO.Modules](https://github.com/namazso/PawnIO.Modules): `AMDFamily17` | 0.2.12 | LGPL-2.1-or-later | reading AMD CPU temperature through PawnIO |

Dear ImGui includes stb_truetype, stb_rect_pack and stb_textedit by Sean Barrett, which
are available under the MIT license or as public domain.

The PawnIO module is included unmodified, as a compiled module that the PawnIO driver
loads; ideOverlay does not link to it. Its source is `AMDFamily17.p` at tag `0.2.12` of
https://github.com/namazso/PawnIO.Modules, and the full text of the LGPL-2.1 is in
`licenses/PawnIO.Modules-LGPL-2.1.txt` next to this file in an install, or
`third_party/pawnio-modules/COPYING` in the source. PawnIO itself is not included: users
install it from https://pawnio.eu.

---

## Dear ImGui

```
The MIT License (MIT)

Copyright (c) 2014-2026 Omar Cornut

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

## PresentMon (PresentData)

```
Copyright (C) 2017-2024 Intel Corporation

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom
the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included
in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES
OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE
OR OTHER DEALINGS IN THE SOFTWARE.
```
