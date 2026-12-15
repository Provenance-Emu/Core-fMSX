# Core-fMSX

Static [fMSX](https://fms.komkon.org/fMSX/) engine for Apple platforms, built
for [Provenance](https://provenance-emu.com), the multi-system emulator for
iPhone, iPad and Apple TV
([App Store](https://apps.apple.com/us/app/provenance-app/id1596862805),
[source](https://github.com/Provenance-Emu/Provenance)). It plays MSX, MSX2 and
MSX2+ games, from cartridges, disks and tapes.

This repository builds only the emulator engine, through its libretro API.
Provenance ships fMSX today as a RetroArch core; a native Provenance wrapper
would link this package instead.

## Use

Add `https://github.com/Provenance-Emu/Core-fMSX.git` at an exact version and
depend on the `libfmsx` product. `#include <libfmsx/libretro.h>` (or
`@import libfmsx;`) gives the standard libretro entry points (`retro_init`,
`retro_load_game`, `retro_run` and so on). The engine also carries
libretro-common, so do not link a second libretro engine that exports the same
`retro_*` or libretro-common symbols into the same image.

fMSX needs the MSX system ROMs (`MSX.ROM`, `MSX2.ROM`, `MSX2EXT.ROM`,
`MSX2P.ROM`, `MSX2PEXT.ROM`, and `DISK.ROM` for disks) in the directory that
the frontend returns for `RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY`. They are not
part of this package.

| Platform | Minimum OS | Architectures |
| --- | --- | --- |
| iOS | 17 | arm64 device, arm64 and x86_64 simulator |
| tvOS | 17 | arm64 device, arm64 and x86_64 simulator |
| macOS | 14 | arm64 and x86_64 |
| Mac Catalyst | 17 | arm64 and x86_64 |
| visionOS | 1 | arm64 device and simulator |
| watchOS | 9 | arm64_32 device, arm64 and x86_64 simulator |

## Layout

- `fmsx/`: submodule, [Provenance-Emu/fmsx-libretro](https://github.com/Provenance-Emu/fmsx-libretro)
  at the commit Provenance uses.
- `engine.json`: engine revision, source allowlist, compiler flags, exported
  headers.
- `smoke/main.c`: test program. It writes a generated MSX1 system ROM to a
  temporary system directory, boots it through the libretro API, and checks the
  picture (a dark blue backdrop), a PSG tone, the sample rate, and that a loaded
  save state replays the same frames and RAM.

## Build and release

The build and release tooling is shared by every `Core-*` repository and lives
in [Provenance-Emu/.github](https://github.com/Provenance-Emu/.github/tree/main/scripts/core), at the commit
pinned in `.github/workflows/package.yml`.

1. Move the `fmsx` submodule and update `revision` in `engine.json` together.
2. Merge to `main`. **Package XCFramework** builds every slice, links the test
   program for every architecture, runs it on macOS and again as a SwiftPM
   consumer, then releases that exact ZIP as the next patch version.

The release waits five minutes after the merge; a second merge in that time
cancels it and releases both together. A merge that changes only CI, docs or
`smoke/` releases nothing. For a minor or major version, run **Package
XCFramework** by hand on `main` with the tag (`vMAJOR.MINOR.PATCH`); later
merges count up from it. The first release, v0.1.0, needs this once.

The release commit points `Package.swift` at the new archive and carries the
tag. It sits on no branch, so `Package.swift` on `main` keeps naming an older
release; depend on a version tag, not on the branch.

## License

fMSX is Copyright (C) Marat Fayzullin. Its source is not public domain and may
not be used commercially without the author's permission; see `fmsx/LICENSE`,
which also ships inside the XCFramework.
