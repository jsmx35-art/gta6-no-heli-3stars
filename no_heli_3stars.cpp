// no_heli_3stars.cpp
// GTA VI (Xbox Series build 1.0.2.1 on LarpCity) mod:
// Prevents Police Helicopter (Service 2) and SWAT Helicopter (Service 8) dispatch
// below MinWantedLevel (default: 4 stars). Helicopters behave 100% vanilla at 4+ stars.
//
// Loaded cleanly as bin\xinput1_4.dll proxy alongside bin\winmm.dll (Mandy Love).
// Hooks via two atomic 8-byte vtable pointer swaps (zero .text modification).

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#pragma comment(lib, "psapi.lib")

// ============================================================================
// Verified RVAs for game_scarlett_master.exe (Xbox Series 1.0.2.1)
// Build SHA-256: b99f876b74d4a77f03af5f878223b27bd647b5c35a79d5decd9f716504239e93
// ============================================================================
static constexpr uintptr_t RVA_HELI_IS_ENABLED      = 0x00B2EDD0; // CDispatchHelicopter::IsEnabled (vt[2])
static constexpr uintptr_t RVA_GET_WANTED_COMP      = 0x00D01E10; // ECS lookup CWanted*(uint32_t pedId)
static constexpr uintptr_t RVA_S2_VT_IS_ENABLED     = 0x063A4350; // Service 2 (PoliceHeli) vtable[2]
static constexpr uintptr_t RVA_S8_VT_IS_ENABLED     = 0x063A4410; // Service 8 (SwatHeli)   vtable[2]
static constexpr uintptr_t RVA_LOCAL_PED_PTR        = 0x0AB56E38; // CPed* g_LocalPlayerPed
static constexpr uintptr_t RVA_ECS_STRIDE           = 0x0ABBEECC; // uint32_t ECS table stride
static constexpr uintptr_t RVA_ECS_TABLE            = 0x0ABBEED8; // uint16_t* ECS component index table
static constexpr uintptr_t RVA_ECS_POOLS            = 0x0ABBEEE8; // void* ECS component pools
static constexpr uintptr_t OFF_PED_ID               = 0x9C;       // uint32_t CPed::m_EntityId
static constexpr uintptr_t OFF_WANTED_LEVEL         = 0x5F2C;     // int32_t CWanted::m_WantedLevel (0..6)
static constexpr uintptr_t OFF_SVC_DISPATCH_TYPE    = 0x08;       // int32_t CDispatchService::m_DispatchType

static const uint8_t SIG_HELI_IS_ENABLED[16] = {
    0x8A, 0x05, 0x7B, 0x6C, 0xE4, 0x08, 0x34, 0x01,
    0x22, 0x81, 0xF0, 0x00, 0x00, 0x00, 0xC3, 0xCC
};

static const uint8_t SIG_GET_WANTED_COMP[16] = {
    0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D,
    0x00, 0x00, 0x06, 0x00, 0x75, 0x23, 0x81, 0xE1
};

// ============================================================================
// Globals & Configuration
// ============================================================================
typedef uint8_t (__fastcall *FnIsEnabled)(void* self);

static HMODULE          g_SelfModule        = nullptr;
static HMODULE          g_RealXInput        = nullptr;
static INIT_ONCE        g_XInputInitOnce    = INIT_ONCE_STATIC_INIT;
static CRITICAL_SECTION g_LogLock;
static bool             g_LogLockReady      = false;
static wchar_t          g_LogPath[MAX_PATH] = {};
static wchar_t          g_IniPath[MAX_PATH] = {};

static volatile LONG    g_ModEnabled        = 1;
static volatile LONG    g_MinWantedLevel    = 4;
static volatile LONG    g_LogEnabled        = 1;

static uintptr_t        g_GameBase          = 0;
static FnIsEnabled      g_OrigHeliIsEnabled = nullptr;

// Track last logged state per service (2 and 8) to avoid log spam
static volatile LONG    g_LastStarsS2       = -1;
static volatile LONG    g_LastStarsS8       = -1;

// ============================================================================
// Logging
// ============================================================================
static void WriteLog(const char* fmt, ...) {
    if (!g_LogEnabled || !g_LogPath[0] || !g_LogLockReady) return;

    SYSTEMTIME st;
    GetLocalTime(&st);

    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    char line[1152];
    int len = snprintf(
        line, sizeof(line),
        "%04u-%02u-%02u %02u:%02u:%02u.%03u  %s\r\n",
        st.wYear, st.wMonth, st.wDay,
        st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
        msg
    );
    if (len <= 0) return;

    EnterCriticalSection(&g_LogLock);
    HANDLE h = CreateFileW(
        g_LogPath,
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, line, (DWORD)len, &written, nullptr);
        CloseHandle(h);
    }
    LeaveCriticalSection(&g_LogLock);
}

// ============================================================================
// Real System32\xinput1_4.dll Lazy Resolver (called from xinput_proxy.asm)
// ============================================================================
static BOOL CALLBACK LoadRealXInputOnce(PINIT_ONCE, PVOID, PVOID*) {
    wchar_t sysDir[MAX_PATH] = {};
    UINT n = GetSystemDirectoryW(sysDir, MAX_PATH);
    if (n > 0 && n < MAX_PATH - 20) {
        wchar_t fullPath[MAX_PATH] = {};
        swprintf_s(fullPath, L"%s\\xinput1_4.dll", sysDir);
        g_RealXInput = LoadLibraryW(fullPath);
    }
    return TRUE;
}

extern "C" void* __stdcall ResolveXInputFunction(uint32_t slotIndex) {
    InitOnceExecuteOnce(&g_XInputInitOnce, LoadRealXInputOnce, nullptr, nullptr);
    if (!g_RealXInput) return nullptr;

    switch (slotIndex) {
        case 0:  return (void*)GetProcAddress(g_RealXInput, "XInputGetState");
        case 1:  return (void*)GetProcAddress(g_RealXInput, "XInputSetState");
        case 2:  return (void*)GetProcAddress(g_RealXInput, "XInputGetCapabilities");
        case 3:  return (void*)GetProcAddress(g_RealXInput, "XInputEnable");
        case 4:  return (void*)GetProcAddress(g_RealXInput, "XInputGetBatteryInformation");
        case 5:  return (void*)GetProcAddress(g_RealXInput, "XInputGetKeystroke");
        case 6:  return (void*)GetProcAddress(g_RealXInput, "XInputGetAudioDeviceIds");
        case 7:  return (void*)GetProcAddress(g_RealXInput, MAKEINTRESOURCEA(100));
        case 8:  return (void*)GetProcAddress(g_RealXInput, MAKEINTRESOURCEA(101));
        case 9:  return (void*)GetProcAddress(g_RealXInput, MAKEINTRESOURCEA(102));
        case 10: return (void*)GetProcAddress(g_RealXInput, MAKEINTRESOURCEA(103));
        case 11: return (void*)GetProcAddress(g_RealXInput, MAKEINTRESOURCEA(104));
        case 12: return (void*)GetProcAddress(g_RealXInput, MAKEINTRESOURCEA(108));
        case 13: return (void*)GetProcAddress(g_RealXInput, MAKEINTRESOURCEA(109));
        default: return nullptr;
    }
}

// ============================================================================
// Pure lock-free wanted level reader (mirrors 0x00D01E10 + CWanted+0x5F2C)
// Returns -1 if player/wanted component is not currently available.
// ============================================================================
static int32_t ReadLocalPlayerWantedLevel(uintptr_t base) {
    __try {
        uintptr_t localPed = *(const volatile uintptr_t*)(base + RVA_LOCAL_PED_PTR);
        if (localPed < 0x10000) return -1;

        uint32_t pedId = *(const volatile uint32_t*)(localPed + OFF_PED_ID);
        if ((pedId & 0x3E0000u) != 0x60000u) return -1;

        uint32_t idx    = pedId & 0x1FFFFu;
        uint32_t stride = *(const volatile uint32_t*)(base + RVA_ECS_STRIDE);
        if (stride == 0 || stride > 0x10000u) return -1;

        const uint16_t* table = *(const uint16_t* const volatile*)(base + RVA_ECS_TABLE);
        if ((uintptr_t)table < 0x10000) return -1;

        uint32_t tableOffset = idx * stride + 0x4Au;
        uint16_t slot = table[tableOffset];
        if (slot == 0xFFFFu) return -1;

        uintptr_t pools = *(const volatile uintptr_t*)(base + RVA_ECS_POOLS);
        if (pools < 0x10000) return -1;

        uint64_t compStride = *(const volatile uint64_t*)(pools + 0x4A8);
        uintptr_t compBase  = *(const volatile uintptr_t*)(pools + 0x4A0);
        if (compBase < 0x10000 || compStride == 0 || compStride > 0x100000u) return -1;

        uintptr_t wantedComp = compBase + (uint64_t)slot * compStride;
        int32_t stars = *(const volatile int32_t*)(wantedComp + OFF_WANTED_LEVEL);
        if (stars < 0 || stars > 6) return -1;
        return stars;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// ============================================================================
// Detour for CDispatchHelicopter::IsEnabled (Service 2 & Service 8 vtable[2])
// ============================================================================
static uint8_t __fastcall Hook_HeliIsEnabled(void* self) {
    FnIsEnabled origFn = g_OrigHeliIsEnabled;
    if (!origFn) return 0;

    uint8_t origResult = origFn(self);
    if (!origResult || !g_ModEnabled) {
        return origResult;
    }

    uintptr_t base = g_GameBase;
    if (!base) return origResult;

    int32_t stars = ReadLocalPlayerWantedLevel(base);
    if (stars < 0) {
        return origResult;
    }

    int32_t svcType = 0;
    __try {
        if ((uintptr_t)self >= 0x10000) {
            svcType = *(const volatile int32_t*)((uintptr_t)self + OFF_SVC_DISPATCH_TYPE);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        svcType = 0;
    }

    LONG minStars = g_MinWantedLevel;
    bool blockHeli = (stars >= 1 && stars < minStars);

    // Log state transitions cleanly (once per star-level change per service)
    if (g_LogEnabled) {
        volatile LONG* lastSlot = (svcType == 8) ? &g_LastStarsS8 : &g_LastStarsS2;
        LONG prev = InterlockedExchange(lastSlot, (LONG)stars);
        if (prev != (LONG)stars) {
            WriteLog(
                "dispatch service %d (%s): wanted=%d stars -> %s (MinWantedLevel=%ld)",
                svcType,
                (svcType == 8) ? "SwatHeli" : "PoliceHeli",
                stars,
                blockHeli ? "BLOCKED (no helicopter)" : "ALLOWED (vanilla)",
                minStars
            );
        }
    }

    return blockHeli ? 0 : origResult;
}

// ============================================================================
// Game image detection & signature verification
// ============================================================================
static bool IsReadableMemory(const void* addr, size_t len) {
    MEMORY_BASIC_INFORMATION mbi = {};
    if (VirtualQuery(addr, &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    DWORD p = mbi.Protect & 0xFF;
    if (p == PAGE_NOACCESS || p == PAGE_EXECUTE) return false;
    if (mbi.Protect & PAGE_GUARD) return false;
    uintptr_t end = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
    return ((uintptr_t)addr + len) <= end;
}

static bool VerifyGameCandidate(uintptr_t base) {
    __try {
        if (!IsReadableMemory((const void*)base, 0x1000)) return false;
        const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)base;
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        if (dos->e_lfanew <= 0 || dos->e_lfanew > 0x1000) return false;
        const IMAGE_NT_HEADERS64* nt = (const IMAGE_NT_HEADERS64*)(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
        if (nt->OptionalHeader.SizeOfImage < 0x0A000000u) return false;

        const void* pIsEnabled = (const void*)(base + RVA_HELI_IS_ENABLED);
        const void* pGetWanted = (const void*)(base + RVA_GET_WANTED_COMP);
        const void* pVtS2      = (const void*)(base + RVA_S2_VT_IS_ENABLED);
        const void* pVtS8      = (const void*)(base + RVA_S8_VT_IS_ENABLED);

        if (!IsReadableMemory(pIsEnabled, sizeof(SIG_HELI_IS_ENABLED))) return false;
        if (!IsReadableMemory(pGetWanted, sizeof(SIG_GET_WANTED_COMP))) return false;
        if (!IsReadableMemory(pVtS2, 8) || !IsReadableMemory(pVtS8, 8)) return false;

        if (memcmp(pIsEnabled, SIG_HELI_IS_ENABLED, sizeof(SIG_HELI_IS_ENABLED)) != 0) return false;
        if (memcmp(pGetWanted, SIG_GET_WANTED_COMP, sizeof(SIG_GET_WANTED_COMP)) != 0) return false;

        uint64_t expectedFn = (uint64_t)(base + RVA_HELI_IS_ENABLED);
        uint64_t vtS2Val = *(const uint64_t*)pVtS2;
        uint64_t vtS8Val = *(const uint64_t*)pVtS8;
        if (vtS2Val != expectedFn || vtS8Val != expectedFn) return false;

        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static uintptr_t FindGameBase() {
    // Pass 1: EnumProcessModules (fast path when LarpCity maps as larp-image-*.dll)
    HMODULE mods[1024];
    DWORD needed = 0;
    if (EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &needed)) {
        DWORD count = needed / sizeof(HMODULE);
        if (count > 1024) count = 1024;
        for (DWORD i = 0; i < count; ++i) {
            uintptr_t b = (uintptr_t)mods[i];
            if (b && VerifyGameCandidate(b)) {
                return b;
            }
        }
    }

    // Pass 2: VirtualQuery scan (fallback if manually mapped outside PEB module list)
    uintptr_t addr = 0x10000;
    MEMORY_BASIC_INFORMATION mbi = {};
    while (addr < 0x7FFFFFFF0000ULL && VirtualQuery((const void*)addr, &mbi, sizeof(mbi)) != 0) {
        uintptr_t regionBase = (uintptr_t)mbi.BaseAddress;
        uintptr_t regionNext = regionBase + mbi.RegionSize;
        if (regionNext <= addr) break;

        if (mbi.State == MEM_COMMIT &&
            mbi.AllocationBase == mbi.BaseAddress &&
            (mbi.Type == MEM_IMAGE || mbi.Type == MEM_MAPPED || mbi.Type == MEM_PRIVATE)) {
            DWORD p = mbi.Protect & 0xFF;
            if (p == PAGE_READONLY || p == PAGE_READWRITE || p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE) {
                if (VerifyGameCandidate(regionBase)) {
                    return regionBase;
                }
            }
        }
        addr = regionNext;
    }

    return 0;
}

static bool PatchVtableSlot(uintptr_t slotAddr, uintptr_t expectedOld, uintptr_t newVal) {
    DWORD oldProt = 0;
    if (!VirtualProtect((void*)slotAddr, sizeof(uint64_t), PAGE_READWRITE, &oldProt)) {
        return false;
    }
    LONGLONG prev = InterlockedCompareExchange64(
        (volatile LONGLONG*)slotAddr,
        (LONGLONG)newVal,
        (LONGLONG)expectedOld
    );
    DWORD dummy = 0;
    VirtualProtect((void*)slotAddr, sizeof(uint64_t), oldProt, &dummy);
    return ((uintptr_t)prev == expectedOld);
}

// ============================================================================
// Paths, INI loading & Background Worker Thread
// ============================================================================
static void InitPathsAndConfig() {
    wchar_t dllPath[MAX_PATH] = {};
    if (GetModuleFileNameW(g_SelfModule, dllPath, MAX_PATH) == 0) return;

    // binDir = directory containing xinput1_4.dll (e.g. <larp>\bin)
    wchar_t binDir[MAX_PATH] = {};
    wcscpy_s(binDir, dllPath);
    wchar_t* lastSlash = wcsrchr(binDir, L'\\');
    if (lastSlash) *lastSlash = L'\0';

    swprintf_s(g_IniPath, L"%s\\no-heli-3stars.ini", binDir);

    // Put log in ..\logs\no-heli-3stars.log if ..\logs exists, else bin\no-heli-3stars.log
    wchar_t parentDir[MAX_PATH] = {};
    wcscpy_s(parentDir, binDir);
    wchar_t* parentSlash = wcsrchr(parentDir, L'\\');
    if (parentSlash) {
        *parentSlash = L'\0';
        wchar_t logsDir[MAX_PATH] = {};
        swprintf_s(logsDir, L"%s\\logs", parentDir);
        DWORD attr = GetFileAttributesW(logsDir);
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
            swprintf_s(g_LogPath, L"%s\\no-heli-3stars.log", logsDir);
        } else {
            swprintf_s(g_LogPath, L"%s\\no-heli-3stars.log", binDir);
        }
    } else {
        swprintf_s(g_LogPath, L"%s\\no-heli-3stars.log", binDir);
    }

    int enabled = GetPrivateProfileIntW(L"NoHeli3Stars", L"Enabled", 1, g_IniPath);
    int minLvl  = GetPrivateProfileIntW(L"NoHeli3Stars", L"MinWantedLevel", 4, g_IniPath);
    int logOn   = GetPrivateProfileIntW(L"NoHeli3Stars", L"Log", 1, g_IniPath);

    if (minLvl < 1) minLvl = 1;
    if (minLvl > 7) minLvl = 7;

    g_ModEnabled     = (enabled != 0) ? 1 : 0;
    g_MinWantedLevel = (LONG)minLvl;
    g_LogEnabled     = (logOn != 0) ? 1 : 0;
}

static DWORD WINAPI ModInitThread(LPVOID) {
    InitPathsAndConfig();

    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    char exePathUtf8[MAX_PATH * 2] = {};
    WideCharToMultiByte(CP_UTF8, 0, exePath, -1, exePathUtf8, sizeof(exePathUtf8), nullptr, nullptr);

    WriteLog(
        "No-Heli-3-Stars v1.0 loaded as xinput1_4.dll proxy; host=%s (pid %lu); Enabled=%ld MinWantedLevel=%ld",
        exePathUtf8, GetCurrentProcessId(), g_ModEnabled, g_MinWantedLevel
    );

    if (!g_ModEnabled) {
        WriteLog("Mod disabled via no-heli-3stars.ini (Enabled=0); exiting init thread.");
        return 0;
    }

    // Wait up to 90 seconds for LarpCity to map game_scarlett_master.exe (1.0.2.1)
    uintptr_t base = 0;
    for (int attempt = 0; attempt < 360; ++attempt) {
        base = FindGameBase();
        if (base != 0) break;
        Sleep(250);
    }

    if (!base) {
        WriteLog("ERROR: game_scarlett_master.exe (build 1.0.2.1) not detected within 90s; no hooks placed.");
        return 0;
    }

    WriteLog("Game detected at 0x%llX (signature verified: build 1.0.2.1)", (unsigned long long)base);

    // Wait briefly so LarpCity finishes binding imports and placing its own startup hooks
    Sleep(2000);

    // Re-verify before patching
    if (!VerifyGameCandidate(base)) {
        WriteLog("ERROR: Game signature changed before patching; aborting safely.");
        return 0;
    }

    g_GameBase          = base;
    g_OrigHeliIsEnabled = (FnIsEnabled)(base + RVA_HELI_IS_ENABLED);

    uintptr_t origFn = base + RVA_HELI_IS_ENABLED;
    uintptr_t hookFn = (uintptr_t)&Hook_HeliIsEnabled;

    bool okS2 = PatchVtableSlot(base + RVA_S2_VT_IS_ENABLED, origFn, hookFn);
    bool okS8 = PatchVtableSlot(base + RVA_S8_VT_IS_ENABLED, origFn, hookFn);

    if (okS2 && okS8) {
        WriteLog(
            "Hooks installed cleanly via atomic vtable swap (S2 PoliceHeli @ 0x%llX, S8 SwatHeli @ 0x%llX -> 0x%llX). Helicopters blocked below %ld stars.",
            (unsigned long long)(base + RVA_S2_VT_IS_ENABLED),
            (unsigned long long)(base + RVA_S8_VT_IS_ENABLED),
            (unsigned long long)hookFn,
            g_MinWantedLevel
        );
    } else {
        WriteLog(
            "ERROR: Vtable patch failed (okS2=%d okS8=%d, lastErr=%lu).",
            okS2 ? 1 : 0, okS8 ? 1 : 0, GetLastError()
        );
    }

    return 0;
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_SelfModule = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
        InitializeCriticalSection(&g_LogLock);
        g_LogLockReady = true;

        HANDLE hThread = CreateThread(nullptr, 0, ModInitThread, nullptr, 0, nullptr);
        if (hThread) {
            CloseHandle(hThread);
        }
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        if (g_LogLockReady) {
            DeleteCriticalSection(&g_LogLock);
            g_LogLockReady = false;
        }
    }
    return TRUE;
}
