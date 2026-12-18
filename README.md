# GTA VI — No Helicopters at 3 Stars (`gta6-no-heli-3stars`)

A lightweight runtime mod for **GTA VI (Xbox Series build `1.0.2.1`) running on LarpCity** that prevents Police and SWAT helicopters from chasing you at **3 wanted stars** — helicopters will only begin spawning at **4+ stars** (configurable via `.ini`).

> **Legal notice:** This repository contains **zero game files, executables, or copyrighted assets**. It only provides original C++/MASM source code for a small runtime memory hook.

---

## Features

- **No police/SWAT helicopters at 1–3 stars**; vanilla helicopter dispatch resumes immediately at **4+ stars**.
- **Configurable threshold:** edit `no-heli-3stars.ini` to change `MinWantedLevel` (e.g. `4`, `5`, `6`) or disable the mod without removing the DLL.
- **Zero game-file modification:** works purely in memory when launched through LarpCity (`larp.exe`).
- **Compatible with `winmm.dll` mods** (such as Protagonist Swap / Mandy Love): loads via a transparent `xinput1_4.dll` proxy forwarding all 14 Windows XInput exports (including undocumented ordinals `100–109`).
- **Safe & clean hooking:** verifies exact build `1.0.2.1` signatures before installing two atomic 8-byte vtable pointer swaps (`InterlockedCompareExchange64`) with zero `.text` patching and SEH-guarded memory reads.
- **Mission-safe:** does not block scripted mission helicopters (only `CDispatchManager` police/SWAT dispatch services at `1 <= stars < MinWantedLevel`).

---

## Installation / Instalación

1. Download `gta6-no-heli-3stars-v1.0.zip` from the [Releases](../../releases) page.
2. Copy **`xinput1_4.dll`** and **`no-heli-3stars.ini`** into your LarpCity `bin\` folder (next to `larp.exe`).
3. Launch the game normally (`series-x.cmd`, `series-s.cmd`, etc.).
4. Check `logs\no-heli-3stars.log` to confirm the mod loaded and hooked cleanly.

To uninstall, simply delete `bin\xinput1_4.dll` and `bin\no-heli-3stars.ini`.

---

## Configuration (`bin\no-heli-3stars.ini`)

```ini
[NoHeli3Stars]
; Minimum wanted level at which police/SWAT helicopters are allowed to spawn (1-6).
; 4 = No helicopters at 1, 2, or 3 stars; normal vanilla helicopters at 4+ stars.
MinWantedLevel=4

; Enable or disable the mod without deleting the DLL (1 = enabled, 0 = disabled)
Enabled=1

; Write activity log to logs\no-heli-3stars.log (1 = yes, 0 = no)
Log=1
```

---

## How It Works (Technical Details)

Targeting `game_scarlett_master.exe` (Xbox Series build `1.0.2.1`, SHA-256 `b99f876b74d4a77f03af5f878223b27bd647b5c35a79d5decd9f716504239e93`):

- In `CDispatchManager` (`base + 0x0A9515A8`), **Service 2** (Police Helicopter, vtable `0x063A4340`) and **Service 8** (SWAT Helicopter, vtable `0x063A4400`) are the only two dispatch services overriding `vtable[2]` (`IsEnabled()` at `base + 0x00B2EDD0`).
- Every frame, `CDispatchService::Update()` checks `vtable[2]` before collecting dispatch orders or spawning units.
- The mod atomically replaces `vtable[2]` on Service 2 (`base + 0x063A4350`) and Service 8 (`base + 0x063A4410`) with `Hook_HeliIsEnabled`.
- Inside the hook, it performs a lock-free read of the local player's `CWanted::m_WantedLevel` (`+0x5F2C`) via the ECS table (`0x00D01E10` layout). When `1 <= stars < MinWantedLevel`, it returns `false`; otherwise it calls the original `IsEnabled()`.

---

## Building From Source

Requirements: **Visual Studio 2022** (Desktop development with C++ / `cl.exe`, `ml64.exe`, `link.exe`).

```bat
build.bat
```

Output: `build\xinput1_4.dll`.

---

## License

[MIT](LICENSE)
