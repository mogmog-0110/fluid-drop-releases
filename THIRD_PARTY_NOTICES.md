# Third-Party Notices

本ソフトウェア（ソースおよび配布バイナリ）は以下の第三者ソフトウェア・アセットを含み、または派生しています。

## PB-MPM (electronicarts/pbmpm)

シミュレーションカーネル（`src/Shaders.cpp` の HLSL）は
[electronicarts/pbmpm](https://github.com/electronicarts/pbmpm)（WebGPU 実装）の
DirectX 12 移植です。BSD-3-Clause:

```
Copyright (c) 2024 Electronic Arts Inc. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice,
   this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.
3. Neither the name of Electronic Arts, Inc. ("EA") nor the names of its
   contributors may be used to endorse or promote products derived from this
   software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
```

## MitiruEngine

ゲーム本体は自作エンジン [MitiruEngine](https://github.com/mogmog-0110/MitiruEngine)
（MIT License, Copyright (c) Yuya Kawamura）上に構築されています。

## Chromium Embedded Framework (CEF)

配布バイナリは HTML/CSS UI のために CEF を同梱します。
BSD 3-Clause License, Copyright (c) Marshall A. Greenblatt. 一部は
Chromium プロジェクト（Copyright (c) The Chromium Authors, BSD 3-Clause）に
由来します。詳細: https://github.com/chromiumembedded/cef

## SDL2

配布バイナリはゲームパッド入力のために SDL2（`SDL2.dll`）を同梱します。
zlib License, Copyright (C) Sam Lantinga. 詳細: https://www.libsdl.org/

## フォント

- **M PLUS Rounded 1c**（`assets/fonts/MPLUSRounded1c-*.ttf`）
  Copyright 2021 The M+ FONTS Project Authors。
  SIL Open Font License 1.1 — 全文は `assets/fonts/MPLUS_OFL.txt`
- **PromptFont**（`assets/fonts/promptfont.ttf`）
  Copyright Yukari "Shinmera" Hafner。
  SIL Open Font License 1.1 — 全文は `assets/fonts/PROMPTFONT_LICENSE.txt`
