# Third-Party Licenses & Notices

SwitchSaber is licensed under the [MIT License](LICENSE). Compiled Nintendo Switch releases (`SwitchSaber.nro`) statically link against the following open-source libraries provided by the devkitPro ecosystem and upstream authors.

---

## Summary of Third-Party Components

| Library | License | Purpose | Upstream |
| :--- | :--- | :--- | :--- |
| **libnx** | ISC | Nintendo Switch userland runtime & HID/EGL interface | https://github.com/switchbrew/libnx |
| **Mesa** (`libEGL`, `libglapi`, `libdrm_nouveau`) | MIT | Hardware-accelerated OpenGL 3.3 Core rendering | https://www.mesa3d.org/ |
| **glad** | MIT | OpenGL function loader | https://github.com/Dav1dde/glad |
| **GLM** | MIT | OpenGL Mathematics library | https://github.com/g-truc/glm |
| **SDL2** | zlib | Audio output subsystem | https://www.libsdl.org/ |
| **libcurl** | curl License (MIT-style) | HTTPS API & range-request client | https://curl.se/ |
| **Jansson** | MIT | JSON serialization & parsing | https://github.com/akheron/jansson |
| **libogg** | BSD-3-Clause | Ogg container framing | https://xiph.org/ogg/ |
| **libvorbis / libvorbisfile** | BSD-3-Clause | Ogg Vorbis audio decoding | https://xiph.org/vorbis/ |
| **opus / opusfile** | BSD-3-Clause | Ogg Opus audio decoding | https://opus-codec.org/ |
| **zlib** | zlib | Compression support | https://zlib.net/ |
| **libmpg123** | **LGPL-2.1-only** | MP3 audio decoding | https://www.mpg123.de/ |

---

## GNU Lesser General Public License v2.1 (LGPL-2.1) Compliance Notice (`libmpg123`)

Compiled `SwitchSaber.nro` binaries statically link **libmpg123**, which is licensed under the **GNU Lesser General Public License version 2.1 (LGPL-2.1)**.

In accordance with Section 6 of the LGPL-2.1:
1. Full source code and build instructions for SwitchSaber are publicly available in this repository (`Makefile`, `source/`), enabling any user to modify or replace `libmpg123` (via devkitPro `switch-mpg123` portlibs) and relink `SwitchSaber.nro`.
2. Upstream `libmpg123` source code and the full LGPL-2.1 license text are available at https://www.mpg123.de/ and https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html.

---

## BSD-3-Clause Notice (`libogg`, `libvorbis`, `opus`, `opusfile`)

Copyright (c) Xiph.Org Foundation and contributors.

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:
- Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
- Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the documentation and/or other materials provided with the distribution.
- Neither the name of the Xiph.Org Foundation nor the names of its contributors may be used to endorse or promote products derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
