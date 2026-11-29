# PrintScreen V5 — License and Third-Party Notices

## Project license

PrintScreen V5 is free software: you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the Free
Software Foundation, either version 3 of the License, or (at your option)
any later version.

Copyright (C) 2026 Bill Lea

This program is distributed in the hope that it will be useful, but WITHOUT
ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
more details. The full license text is in [LICENSE](LICENSE).

SPDX-License-Identifier: `GPL-3.0-or-later`

### Why GPL

PrintScreen V5 statically links [CommonLibSSE-NG](https://github.com/alandtse/CommonLibSSE-NG)
v6.4.0, which is licensed GPL-3.0-or-later. The compiled plugin
(`Printscreen.dll`) is therefore a combined work with CommonLibSSE-NG and
must be distributed under GPL-compatible terms. To keep the source and the
binary under one consistent license, the project as a whole is licensed
GPL-3.0-or-later starting with PrintScreen 5.0.0.

Earlier PrintScreen releases (4.x and below) were licensed MIT and built
against MIT-licensed CommonLibSSE-NG (3.7.0 through 4.39.3). Those releases
remain available under their original terms; this relicense applies to
5.0.0 and later only.

### Obligations when redistributing Printscreen.dll

Anyone who distributes the compiled plugin (on Nexus Mods, GitHub Releases,
in a modlist, or elsewhere) must, per GPL-3.0 section 6:

1. **Provide Corresponding Source.** Either bundle the source with the
   binary or give a written offer / durable link to it. The source must be
   the exact revision used for the build and must identify the
   CommonLibSSE-NG revision (currently Git tag `v6.4.0`, commit
   `e7863a71523a2896c92ea9d3105c0d121dcdba0d`) and the build steps.
   The canonical source is https://github.com/Bill-Lea/Printscreenv5.
   Each release is tagged (`v5.0.0` for PrintScreen 5.0.0) and the
   matching GitHub Release carries a `Printscreen-<version>-corresponding-source.7z`
   bundle containing this repository plus the source of every statically
   linked dependency, as produced by `tools/Make-CorrespondingSource.ps1`.
   Build steps are in [BUILD.md](BUILD.md).
2. **Include the license texts.** Ship [LICENSE](LICENSE) (GPL-3.0),
   [LICENSE-CommonLibSSE-NG-EXCEPTIONS.md](LICENSE-CommonLibSSE-NG-EXCEPTIONS.md),
   and this file alongside the binary.
3. **Preserve notices.** Do not remove copyright or license notices from
   the source or this file.
4. **Add no further restrictions.** Distribution terms (for example Nexus
   Mods permission settings) must not forbid redistribution or
   modification, because the GPL grants those rights to every recipient.

---

## 1. CommonLibSSE-NG (v6.4.0)

- **Source:** https://github.com/alandtse/CommonLibSSE-NG
- **Version:** v6.4.0, Git tag `v6.4.0`, commit
  `e7863a71523a2896c92ea9d3105c0d121dcdba0d` (fetched via CMake
  FetchContent, see the top-level `CMakeLists.txt`)
- **License:** GPL-3.0-or-later WITH Modding Exception AND GPL-3.0 Linking
  Exception (with Corresponding Source)
- **Linkage:** static library compiled into `Printscreen.dll`
- **Copyright:** the CommonLibSSE-NG contributors; originally based on
  code © 2018 Ryan-rsm-McKenzie under MIT (see below)

CommonLibSSE-NG was relicensed from MIT to GPL-3.0-or-later on
2026-07-26 (upstream PR #238), effective from v5.0.0. Versions 4.39.3 and
earlier remain MIT.

The full GPL-3.0 text is in [LICENSE](LICENSE) (identical to upstream's
`COPYING`). The two additional permissions granted by upstream are
reproduced verbatim below and in
[LICENSE-CommonLibSSE-NG-EXCEPTIONS.md](LICENSE-CommonLibSSE-NG-EXCEPTIONS.md).

### Scope of the exceptions

Upstream defines the terms used in the exceptions as follows:

- **Modded Code:** Skyrim (and its variants), and hardware drivers that
  enable functionality via proprietary SDKs such as Nvidia DLSS/Streamline
  and AMD FidelityFX FSR3.
- **Modding Libraries:** SKSE and Windows.

The Modding Exception does **not** cover plugin code. Upstream states that a
plugin that statically links CommonLibSSE-NG forms a combined work and must
itself be licensed GPL-3.0-or-later or under a GPL-compatible license. That
is why PrintScreen V5 is licensed GPL-3.0-or-later.

### Exception text (verbatim from upstream `EXCEPTIONS.md`)

```
This Program is intended to be used with and modify existing code (the
"Modded Code") and to build a robust modding community with open source
principles. The purpose of this exception is to address issues when an open
source modding community interacts with potentially proprietary code. In
addition, the modding community often uses libraries (the "Modding
Libraries") under licenses that may be incompatible with the GPL ("Modding
Library Licenses").

===

Modding Exception

In addition, as a special exception, the authors give You the additional
right to link the code of this Program with the existing code that this
Program is intended to be used with or modify and to distribute linked
combinations including the two, subject to the limitations in this
paragraph. Modded Code permitted under this exception may link to the code
of this Program without causing the Modded Code and portion of the combined
work corresponding to the Modded Code to be covered by the GNU General
Public License. You must obey the GNU General Public License in all
respects for all of the Program code and other code used in conjunction
with the Program except the Modded Code covered by this exception. If you
modify this file, you may extend this exception to your version of the
file, but you are not obligated to do so. If you do not wish to provide
this exception without modification, you must delete this exception
statement from your version and license this file solely under the GPL
without exception.

===

GPL-3.0 Linking Exception (with Corresponding Source)

Additional permission under GNU GPL version 3 section 7

If you modify this Program, or any covered work, by linking or combining it
with Modding Libraries (or a modified version thereof), containing parts
covered by the terms of Modding Library Licenses, the licensors of this
Program grant you additional permission to convey the resulting work.
Corresponding Source for a non-source form of such a combination shall
include the source code for the parts of Modding Libraries used as well as
that of the covered work.
```

### Legacy MIT attribution

CommonLibSSE-NG is derived from CommonLibSSE, originally released under
MIT. Upstream keeps this notice at `licenses/LICENSE-MIT` for historical
attribution; it is **not** the current license of CommonLibSSE-NG.

```
MIT License

Copyright (c) 2018 Ryan-rsm-McKenzie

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

### CommonLibSSE-NG's own dependencies

CommonLibSSE-NG pulls in DirectXMath, DirectXTK, fmt, nlohmann-json,
rapidcsv, simpleini, spdlog, toml11 and xbyak through vcpkg, and bundles
OpenVR as a Git submodule. In this build the REX INI/JSON/TOML helpers,
Xbyak trampoline support, Skyrim VR support, and tests are all disabled
(see the top-level `CMakeLists.txt`), so OpenVR (BSD-3-Clause, © 2015 Valve
Corporation) and xbyak are not linked into `Printscreen.dll`. The remaining
libraries are covered in the sections below. CommonLibSSE-NG also vendors
the hde64 instruction-length decoder from MinHook when
`SKSE_SUPPORT_PATCH_SAFETY` is ON (the default, and ON in this build); see
section 15.

---

## 2. DirectXTex

- **Source:** https://github.com/microsoft/DirectXTex
- **License:** MIT
- **Copyright:** © Microsoft Corporation

```
MIT License

Copyright (c) Microsoft Corporation.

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

---

## 3. DirectXMath

- **Source:** https://github.com/microsoft/DirectXMath
- **License:** MIT
- **Copyright:** © Microsoft Corporation

Used by DirectXTex and CommonLibSSE-NG. Same MIT terms as DirectXTex above.

---

## 4. DirectX Tool Kit (DirectXTK)

- **Source:** https://github.com/microsoft/DirectXTK
- **License:** MIT
- **Copyright:** © Microsoft Corporation

Same MIT terms as DirectXTex above.

---

## 5. spdlog

- **Source:** https://github.com/gabime/spdlog
- **License:** MIT
- **Copyright:** © 2016 Gabi Melman

```
The MIT License (MIT)

Copyright (c) 2016 Gabi Melman.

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

---

## 6. fmt

- **Source:** https://github.com/fmtlib/fmt
- **License:** MIT (with an optional exception permitting binary
  distribution without the notice; the notice is retained here anyway)
- **Copyright:** © 2012-present Victor Zverovich and {fmt} contributors

Same MIT terms as spdlog above.

---

## 7. nlohmann-json

- **Source:** https://github.com/nlohmann/json
- **License:** MIT
- **Copyright:** © 2013-2025 Niels Lohmann

```
MIT License

Copyright (c) 2013-2025 Niels Lohmann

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

---

## 8. lodepng

- **Source:** https://github.com/lvandeve/lodepng
- **License:** zlib License
- **Copyright:** © 2005-2018 Lode Vandevenne

Linked when found (CMake option `PRINTSCREEN_WITH_LODEPNG`, default ON).

```
Copyright (c) 2005-2018 Lode Vandevenne

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

    1. The origin of this software must not be misrepresented; you must not
    claim that you wrote the original software. If you use this software
    in a product, an acknowledgment in the product documentation would be
    appreciated but is not required.

    2. Altered source versions must be plainly marked as such, and must not be
    misrepresented as being the original software.

    3. This notice may not be removed or altered from any source
    distribution.
```

---

## 9. libpng (with APNG feature)

- **Source:** https://github.com/pnggroup/libpng
- **License:** PNG Reference Library License version 2 (libpng license)
- **Copyright:** © 1995-2025 The PNG Reference Library Authors;
  © 2018-2025 Cosmin Truta; © 2000-2002, 2004, 2006-2018 Glenn Randers-Pehrson;
  © 1996-1997 Andreas Dilger; © 1995-1996 Guy Eric Schalnat, Group 42, Inc.

Linked when found by CMake `find_package(PNG)`.

```
PNG Reference Library License version 2

Permission is hereby granted to use, copy, modify, and distribute this
software, or portions hereof, for any purpose, without fee, subject to
the following restrictions:

 1. The origin of this software must not be misrepresented. You must
    not claim that you wrote the original software. If you use this
    software in a product, an acknowledgment in the product
    documentation would be appreciated, but is not required.

 2. Altered source versions must be plainly marked as such and must not
    be misrepresented as being the original software.

 3. This Copyright notice may not be removed or altered from any
    source or altered source distribution.
```

---

## 10. zlib (libpng dependency)

- **Source:** https://zlib.net
- **License:** zlib License
- **Copyright:** © 1995-2022 Jean-loup Gailly and Mark Adler

Pulled in by libpng. Same zlib terms as lodepng above.

---

## 11. rapidcsv

- **Source:** https://github.com/d99kris/rapidcsv
- **License:** BSD-3-Clause
- **Copyright:** © 2017 Kristofer Berggren

Dependency of CommonLibSSE-NG. Not used directly by PrintScreen source.

```
BSD 3-Clause License

Copyright (c) 2017, Kristofer Berggren
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its
   contributors may be used to endorse or promote products derived from
   this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

---

## 12. simpleini

- **Source:** https://github.com/brofield/simpleini
- **License:** MIT
- **Copyright:** © 2006-2024 Brodie Thiesfield

Dependency of CommonLibSSE-NG (REX INI helpers, disabled in this build).
Same MIT terms as spdlog above.

---

## 13. toml11

- **Source:** https://github.com/ToruNiina/toml11
- **License:** MIT
- **Copyright:** © 2017 Toru Niina

Dependency of CommonLibSSE-NG (REX TOML helpers, disabled in this build).
Same MIT terms as spdlog above.

---

## 14. xbyak

- **Source:** https://github.com/herumi/xbyak
- **License:** BSD-3-Clause
- **Copyright:** © 2007 MITSUNARI Shigeo

Declared in `vcpkg.json` and by CommonLibSSE-NG, but disabled at the
CommonLibSSE level (`SKSE_SUPPORT_XBYAK OFF`), so it is not linked into
`Printscreen.dll`. The BSD-3-Clause notice (same form as rapidcsv above,
with copyright holder MITSUNARI Shigeo) applies only if that option is
turned on.

---

## 15. hde64 (Hacker Disassembler Engine 64, from MinHook)

- **Source:** https://github.com/TsudaKageyu/minhook (files `src/hde/hde64.c`,
  `src/hde/hde64.h`, `src/hde/pstdint.h`, `src/hde/table64.h`)
- **Version:** MinHook Git tag `v1.3.4` (fetched by CommonLibSSE-NG via CMake
  FetchContent; only the `src/hde` subdirectory is compiled)
- **License:** BSD-2-Clause
- **Copyright:** © 2009-2017 Tsuda Kageyu (MinHook);
  © 2008-2009 Vyacheslav Patkov (Hacker Disassembler Engine)

Compiled into CommonLibSSE-NG's `Trampoline.cpp` patch-site validation when
`SKSE_SUPPORT_PATCH_SAFETY` is ON, and therefore linked into
`Printscreen.dll`. The BSD-2-Clause license requires that the following
notice be reproduced in the documentation accompanying binary distributions.

```
MinHook - The Minimalistic API Hooking Library for x64/x86
Copyright (C) 2009-2017 Tsuda Kageyu.
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:

 1. Redistributions of source code must retain the above copyright
    notice, this list of conditions and the following disclaimer.
 2. Redistributions in binary form must reproduce the above copyright
    notice, this list of conditions and the following disclaimer in the
    documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
"AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER
OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

================================================================================
Portions of this software are Copyright (c) 2008-2009, Vyacheslav Patkov.
================================================================================
Hacker Disassembler Engine 64 C
Copyright (c) 2008-2009, Vyacheslav Patkov.
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:

 1. Redistributions of source code must retain the above copyright
    notice, this list of conditions and the following disclaimer.
 2. Redistributions in binary form must reproduce the above copyright
    notice, this list of conditions and the following disclaimer in the
    documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
"AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE REGENTS OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

---

## 16. OpenCV (4.12.0)

- **Source:** https://github.com/opencv/opencv (vcpkg port `opencv4`,
  version 4.12.0, default features off, features `core` and `thread`)
- **License:** Apache-2.0
- **Copyright:** © the OpenCV contributors listed in the `COPYRIGHT` file of
  the OpenCV source tree

Statically linked into `Printscreen.dll` for the panorama edge fill
(`src/Panorama/EdgeFill`). Only the `core`, `imgproc` and `photo` modules
are linked. When OpenCV is not found at configure time the edge-fill
processor is left out of the build and panoramas are written unfilled.

Apache-2.0 is compatible with GPL-3.0, so the combined work remains under
GPL-3.0-or-later. Apache-2.0 section 4 requires that recipients of the
binary receive a copy of the license and that the upstream notices be
retained. The text below is the license and notice set that vcpkg installs
for this port (`share/opencv4/copyright`): the Apache License 2.0, plus the
Berkeley SoftFloat notice (compiled into OpenCV `core`) and the
`chi_table.h` notice that OpenCV ships with its sources.

```
LICENSE:


                                 Apache License
                           Version 2.0, January 2004
                        http://www.apache.org/licenses/

   TERMS AND CONDITIONS FOR USE, REPRODUCTION, AND DISTRIBUTION

   1. Definitions.

      "License" shall mean the terms and conditions for use, reproduction,
      and distribution as defined by Sections 1 through 9 of this document.

      "Licensor" shall mean the copyright owner or entity authorized by
      the copyright owner that is granting the License.

      "Legal Entity" shall mean the union of the acting entity and all
      other entities that control, are controlled by, or are under common
      control with that entity. For the purposes of this definition,
      "control" means (i) the power, direct or indirect, to cause the
      direction or management of such entity, whether by contract or
      otherwise, or (ii) ownership of fifty percent (50%) or more of the
      outstanding shares, or (iii) beneficial ownership of such entity.

      "You" (or "Your") shall mean an individual or Legal Entity
      exercising permissions granted by this License.

      "Source" form shall mean the preferred form for making modifications,
      including but not limited to software source code, documentation
      source, and configuration files.

      "Object" form shall mean any form resulting from mechanical
      transformation or translation of a Source form, including but
      not limited to compiled object code, generated documentation,
      and conversions to other media types.

      "Work" shall mean the work of authorship, whether in Source or
      Object form, made available under the License, as indicated by a
      copyright notice that is included in or attached to the work
      (an example is provided in the Appendix below).

      "Derivative Works" shall mean any work, whether in Source or Object
      form, that is based on (or derived from) the Work and for which the
      editorial revisions, annotations, elaborations, or other modifications
      represent, as a whole, an original work of authorship. For the purposes
      of this License, Derivative Works shall not include works that remain
      separable from, or merely link (or bind by name) to the interfaces of,
      the Work and Derivative Works thereof.

      "Contribution" shall mean any work of authorship, including
      the original version of the Work and any modifications or additions
      to that Work or Derivative Works thereof, that is intentionally
      submitted to Licensor for inclusion in the Work by the copyright owner
      or by an individual or Legal Entity authorized to submit on behalf of
      the copyright owner. For the purposes of this definition, "submitted"
      means any form of electronic, verbal, or written communication sent
      to the Licensor or its representatives, including but not limited to
      communication on electronic mailing lists, source code control systems,
      and issue tracking systems that are managed by, or on behalf of, the
      Licensor for the purpose of discussing and improving the Work, but
      excluding communication that is conspicuously marked or otherwise
      designated in writing by the copyright owner as "Not a Contribution."

      "Contributor" shall mean Licensor and any individual or Legal Entity
      on behalf of whom a Contribution has been received by Licensor and
      subsequently incorporated within the Work.

   2. Grant of Copyright License. Subject to the terms and conditions of
      this License, each Contributor hereby grants to You a perpetual,
      worldwide, non-exclusive, no-charge, royalty-free, irrevocable
      copyright license to reproduce, prepare Derivative Works of,
      publicly display, publicly perform, sublicense, and distribute the
      Work and such Derivative Works in Source or Object form.

   3. Grant of Patent License. Subject to the terms and conditions of
      this License, each Contributor hereby grants to You a perpetual,
      worldwide, non-exclusive, no-charge, royalty-free, irrevocable
      (except as stated in this section) patent license to make, have made,
      use, offer to sell, sell, import, and otherwise transfer the Work,
      where such license applies only to those patent claims licensable
      by such Contributor that are necessarily infringed by their
      Contribution(s) alone or by combination of their Contribution(s)
      with the Work to which such Contribution(s) was submitted. If You
      institute patent litigation against any entity (including a
      cross-claim or counterclaim in a lawsuit) alleging that the Work
      or a Contribution incorporated within the Work constitutes direct
      or contributory patent infringement, then any patent licenses
      granted to You under this License for that Work shall terminate
      as of the date such litigation is filed.

   4. Redistribution. You may reproduce and distribute copies of the
      Work or Derivative Works thereof in any medium, with or without
      modifications, and in Source or Object form, provided that You
      meet the following conditions:

      (a) You must give any other recipients of the Work or
          Derivative Works a copy of this License; and

      (b) You must cause any modified files to carry prominent notices
          stating that You changed the files; and

      (c) You must retain, in the Source form of any Derivative Works
          that You distribute, all copyright, patent, trademark, and
          attribution notices from the Source form of the Work,
          excluding those notices that do not pertain to any part of
          the Derivative Works; and

      (d) If the Work includes a "NOTICE" text file as part of its
          distribution, then any Derivative Works that You distribute must
          include a readable copy of the attribution notices contained
          within such NOTICE file, excluding those notices that do not
          pertain to any part of the Derivative Works, in at least one
          of the following places: within a NOTICE text file distributed
          as part of the Derivative Works; within the Source form or
          documentation, if provided along with the Derivative Works; or,
          within a display generated by the Derivative Works, if and
          wherever such third-party notices normally appear. The contents
          of the NOTICE file are for informational purposes only and
          do not modify the License. You may add Your own attribution
          notices within Derivative Works that You distribute, alongside
          or as an addendum to the NOTICE text from the Work, provided
          that such additional attribution notices cannot be construed
          as modifying the License.

      You may add Your own copyright statement to Your modifications and
      may provide additional or different license terms and conditions
      for use, reproduction, or distribution of Your modifications, or
      for any such Derivative Works as a whole, provided Your use,
      reproduction, and distribution of the Work otherwise complies with
      the conditions stated in this License.

   5. Submission of Contributions. Unless You explicitly state otherwise,
      any Contribution intentionally submitted for inclusion in the Work
      by You to the Licensor shall be under the terms and conditions of
      this License, without any additional terms or conditions.
      Notwithstanding the above, nothing herein shall supersede or modify
      the terms of any separate license agreement you may have executed
      with Licensor regarding such Contributions.

   6. Trademarks. This License does not grant permission to use the trade
      names, trademarks, service marks, or product names of the Licensor,
      except as required for reasonable and customary use in describing the
      origin of the Work and reproducing the content of the NOTICE file.

   7. Disclaimer of Warranty. Unless required by applicable law or
      agreed to in writing, Licensor provides the Work (and each
      Contributor provides its Contributions) on an "AS IS" BASIS,
      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or
      implied, including, without limitation, any warranties or conditions
      of TITLE, NON-INFRINGEMENT, MERCHANTABILITY, or FITNESS FOR A
      PARTICULAR PURPOSE. You are solely responsible for determining the
      appropriateness of using or redistributing the Work and assume any
      risks associated with Your exercise of permissions under this License.

   8. Limitation of Liability. In no event and under no legal theory,
      whether in tort (including negligence), contract, or otherwise,
      unless required by applicable law (such as deliberate and grossly
      negligent acts) or agreed to in writing, shall any Contributor be
      liable to You for damages, including any direct, indirect, special,
      incidental, or consequential damages of any character arising as a
      result of this License or out of the use or inability to use the
      Work (including but not limited to damages for loss of goodwill,
      work stoppage, computer failure or malfunction, or any and all
      other commercial damages or losses), even if such Contributor
      has been advised of the possibility of such damages.

   9. Accepting Warranty or Additional Liability. While redistributing
      the Work or Derivative Works thereof, You may choose to offer,
      and charge a fee for, acceptance of support, warranty, indemnity,
      or other liability obligations and/or rights consistent with this
      License. However, in accepting such obligations, You may act only
      on Your own behalf and on Your sole responsibility, not on behalf
      of any other Contributor, and only if You agree to indemnify,
      defend, and hold each Contributor harmless for any liability
      incurred by, or claims asserted against, such Contributor by reason
      of your accepting any such warranty or additional liability.

   END OF TERMS AND CONDITIONS

   APPENDIX: How to apply the Apache License to your work.

      To apply the Apache License to your work, attach the following
      boilerplate notice, with the fields enclosed by brackets "[]"
      replaced with your own identifying information. (Don't include
      the brackets!)  The text should be enclosed in the appropriate
      comment syntax for the file format. We also recommend that a
      file or class name and description of purpose be included on the
      same "printed page" as the copyright notice for easier
      identification within third-party archives.

   Copyright [yyyy] [name of copyright owner]

   Licensed under the Apache License, Version 2.0 (the "License");
   you may not use this file except in compliance with the License.
   You may obtain a copy of the License at

       http://www.apache.org/licenses/LICENSE-2.0

   Unless required by applicable law or agreed to in writing, software
   distributed under the License is distributed on an "AS IS" BASIS,
   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
   See the License for the specific language governing permissions and
   limitations under the License.


SoftFloat-COPYING.txt:


License for Berkeley SoftFloat Release 3c

John R. Hauser
2017 February 10

The following applies to the whole of SoftFloat Release 3c as well as to
each source file individually.

Copyright 2011, 2012, 2013, 2014, 2015, 2016, 2017 The Regents of the
University of California.  All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

 1. Redistributions of source code must retain the above copyright notice,
    this list of conditions, and the following disclaimer.

 2. Redistributions in binary form must reproduce the above copyright
    notice, this list of conditions, and the following disclaimer in the
    documentation and/or other materials provided with the distribution.

 3. Neither the name of the University nor the names of its contributors
    may be used to endorse or promote products derived from this software
    without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS "AS IS", AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE, ARE
DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.


mscr-chi_table_LICENSE.txt:

                          License Agreement
                          For chi_table.h

Copyright (C) 2007 Per-Erik Forssen, all rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

  * Redistribution's of source code must retain the above copyright notice,
    this list of conditions and the following disclaimer.

  * Redistribution's in binary form must reproduce the above copyright notice,
    this list of conditions and the following disclaimer in the documentation
    and/or other materials provided with the distribution.

  * The name of the copyright holders may not be used to endorse or promote products
    derived from this software without specific prior written permission.

This software is provided by the copyright holders and contributors "as is" and
any express or implied warranties, including, but not limited to, the implied
warranties of merchantability and fitness for a particular purpose are disclaimed.
In no event shall the Intel Corporation or contributors be liable for any direct,
indirect, incidental, special, exemplary, or consequential damages
(including, but not limited to, procurement of substitute goods or services;
loss of use, data, or profits; or business interruption) however caused
and on any theory of liability, whether in contract, strict liability,
or tort (including negligence or otherwise) arising in any way out of
the use of this software, even if advised of the possibility of such damage.
```

---

## Windows system libraries

`Printscreen.dll` also links against Direct3D 11, DXGI, Windows Imaging
Component, Media Foundation, and the Windows SDK / MSVC C runtime
(`x64-windows-static-md` triplet, dynamic CRT). These are System Libraries
under GPL-3.0 section 1 and are excluded from Corresponding Source. Skyrim
Special Edition and SKSE are covered by the CommonLibSSE-NG Modding
Exception above and are not distributed with this mod.

---

## License summary

| Component | License | Linked into DLL |
|---|---|---|
| PrintScreen V5 (this project) | GPL-3.0-or-later | yes |
| CommonLibSSE-NG 6.4.0 | GPL-3.0-or-later WITH Modding Exception AND GPL-3.0 Linking Exception | yes (static) |
| DirectXTex, DirectXTK, DirectXMath | MIT | yes |
| spdlog, fmt | MIT | yes |
| nlohmann-json | MIT | yes |
| lodepng | zlib | yes, when found |
| libpng, zlib | libpng / zlib | yes, when found |
| rapidcsv | BSD-3-Clause | transitively, via CommonLibSSE-NG |
| hde64 (MinHook v1.3.4) | BSD-2-Clause | yes, via CommonLibSSE-NG (`SKSE_SUPPORT_PATCH_SAFETY`) |
| OpenCV 4.12.0 (core, imgproc, photo) | Apache-2.0 | yes (static), when found; panorama edge fill |
| simpleini, toml11 | MIT | no (REX helpers disabled) |
| xbyak | BSD-3-Clause | no (disabled) |
| OpenVR | BSD-3-Clause | no (VR disabled) |

The combined work is distributed under GPL-3.0-or-later. Every other
component is under a permissive license compatible with the GPL, and their
notices are retained above as those licenses require. Distributing the
compiled DLL requires providing Corresponding Source; see the
"Obligations when redistributing" section at the top of this file.
