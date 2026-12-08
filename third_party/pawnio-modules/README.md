# PawnIO modules

The AMD module the overlay loads into PawnIO to read CPU temperature (M6). It is built
into the exe as a resource (`res/app.rc`) and sent to the PawnIO driver when CPU temp is
shown. PawnIO itself is not here: the user installs it (https://pawnio.eu), and the
settings window's **Install PawnIO** downloads its official installer (`src/sys/GetPawnIo.cpp`).

- Upstream: https://github.com/namazso/PawnIO.Modules
- Pinned: release `0.2.12` (17 November 2026), asset `release_0_2_12.zip`
  (SHA-256 `09698897ce19b92f1043a2e322cfcf0b1fe823e0b576971b178a65244fb0af9d`)
- License: LGPL-2.1-or-later (`COPYING`). Source of this module: `AMDFamily17.p` at that tag.

## What is here

| File | Purpose |
|---|---|
| `AMDFamily17.bin` | The signed, compiled module, unmodified from the release (SHA-256 `dae74615761b78bdf064dfb3e136252ddcc6fc727d88f14738d0e5800d427a91`) |
| `COPYING` | The license, from the same release |

## What the overlay uses

Only `ioctl_read_smn` with `0x00059800` (THM_TCON_CUR_TMP), on AMD families 17h to 1Ah.
The module checks the CPU itself and refuses anything else.
