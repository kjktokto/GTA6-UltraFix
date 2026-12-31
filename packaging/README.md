# Packaging notes

FixedGPUDLSS has no runtime services or bundled native libraries. Packages only need the binary,
profiles, LUT assets, docs and license.

## Installed layout

`cmake --install` (prefix `/usr/local` or `/usr` on Linux, `<prefix>` on Windows):

```text
<prefix>/bin/fixedgpudlss            (fixedgpudlss.exe on Windows)
<prefix>/share/fixedgpudlss/profiles/*.json
<prefix>/share/fixedgpudlss/assets/luts/*.cube
<prefix>/share/doc/FixedGPUDLSS/*.md
```

At runtime the binary checks, in order for profiles:

1. `<source>/config/profiles` (only when built from a source tree that still exists)
2. `./config/profiles`
3. `<exe>/profiles`
4. `<exe>/../share/fixedgpudlss/profiles` and `<exe>/../share/FixedGPUDLSS/profiles`
5. `<configDir>/profiles` (`~/.config/fixedgpudlss/profiles` on Linux, `%APPDATA%\FixedGPUDLSS\profiles` on Windows)
6. `$FGD_PROFILES_DIR`

Assets follow the same pattern with `assets/` and `$FGD_ASSETS_DIR`.

## Arch Linux (`PKGBUILD`)

`PKGBUILD` builds a local tarball `fixedgpudlss-0.1.0.tar.gz` with CMake + Ninja, runs CTest in
`check()` and installs via CMake. To create the tarball from a checkout named `FixedGPUDlss`:

```sh
tar -C /path/to -czf packaging/fixedgpudlss-0.1.0.tar.gz \
  --exclude='build*' --exclude='.git' --transform 's,^FixedGPUDlss,fixedgpudlss-0.1.0,' FixedGPUDlss
cd packaging
makepkg -si
```

For an official/AUR package, replace `source=()` with a versioned release URL and a real
`sha256sums` entry, and update `url` to the canonical repository.

Optional runtime packages: `vkbasalt` (CAS/DLS/LUT effects), `vulkan-tools`, `pciutils`, `dxvk`
(Steam Proton normally brings its own DXVK). The package includes `.json` under
`/usr/share/fixedgpudlss/profiles` and `.cube` files under `/usr/share/fixedgpudlss/assets/luts`.

## Windows (`build-windows.ps1`)

From a Developer PowerShell with CMake and Visual Studio 2022 installed:

```powershell
powershell -ExecutionPolicy Bypass -File packaging\build-windows.ps1
```

The script configures a Visual Studio 17 2022 x64 build in `build-windows`, builds the selected
configuration (Release by default), runs CTest, and invokes CPack to produce a ZIP in
`build-windows\package`.

A portable layout can also be assembled manually:

```text
FixedGPUDLSS/
├── fixedgpudlss.exe
├── profiles/*.json
└── assets/luts/*.cube
```

The executable finds `profiles/` and `assets/` next to itself, so no installer or registry entries
are needed. (CPack's default ZIP uses `bin/` + `share/`; both layouts are supported by the runtime
search order.)

## CPack (any platform)

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
cpack --config build/CPackConfig.cmake -B build/package
```

`TGZ` is selected on non-Windows, `ZIP` on Windows. The archive contains the standard install
layout. Version bumps belong in `CMakeLists.txt` (`project(... VERSION ...)`) and
`packaging/PKGBUILD` (`pkgver`).

## Release checklist

- [ ] Linux Debug + Release build and `ctest` pass.
- [ ] Windows Release build and `ctest -C Release` pass.
- [ ] `fixedgpudlss --help`, `gpu`, `profiles`, `diagnose`, `analyze-image` smoke tests pass.
- [ ] All `config/profiles/*.json` are valid; every `${VAR}` is documented in `docs/PROFILES.md`.
- [ ] `.cube` assets match `assets/luts/generate_luts.py` output.
- [ ] `README.md` version/features, `docs/PROFILES.md`, `CHANGELOG.md` updated.
- [ ] Package/archive tested on a clean machine (profiles and assets load; `profiles` lists 10).
- [ ] No proprietary DLLs, game files, or personal paths are included in the archive.

