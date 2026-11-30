# Third-Party Notices

This repository bundles or compiles against the following third-party components:

## 1. Dear ImGui (`studio/third_party/imgui`)

- **Version**: v1.91.9b-docking
- **License**: The MIT License (MIT)
- **Copyright**: Copyright (c) 2014-2025 Omar Cornut
- **License text**: See [studio/third_party/imgui/LICENSE.txt](studio/third_party/imgui/LICENSE.txt).

```text
The MIT License (MIT)

Copyright (c) 2014-2025 Omar Cornut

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

## 2. MIRA (`mhw_rng`) Public Plugin SDK Headers (`include/mhw_*.h`)

- **Files**: `mhw_rng_api.h`, `mhw_world_api.h`, `mhw_1523_world.h`, `mhw_rng_math.h`, `mhw_thk_api.h`, `mhw_crit_api.h`
- **Source / Author**: MIRA (`mhw_rng`) project (`Miraboreasyu`) — standalone MIT-licensed C ABI SDK headers synced from the companion `mhw_rng` repository.
- **Role**: Pure C ABI plugin and service interop headers for Monster Hunter: World (Iceborne 15.23) under MIRA (`mhw_rng`).

## 3. Better-IN-Q Public C ABI Header (`include/betterinq_api.h`)

- **File**: `include/betterinq_api.h`
- **Source / Attribution**: Better-IN-Q (`BetterINQ_ApiV1` public C interop header, redistributed for ABI compatibility; standalone Better-IN-Q plugin binary is not bundled in this repository).
- **Role**: Public C ABI header (`BetterINQ_ApiV1`) used to integrate deterministic quest restarts, status polling, and loadout set switching with `BetterINQ.dll`.
