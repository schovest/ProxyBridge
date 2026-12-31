// ui/startup.h - single-instance guard + "Start Client at Logon" (Windows Task Scheduler logon task).
//
// Unity-build include: pulled into main.c (uses only Win32 + APP-independent state).
//
// "Start Client at Logon" is implemented as a per-user task in Task Scheduler instead of a
// HKCU\...\Run value. The task is deliberately configured to keep running:
//   * LogonTrigger for the current user - the GUI needs a desktop and a notification area,
//     so a boot trigger (session 0) would not work for it;
//   * ExecutionTimeLimit = PT0S - the Task Scheduler option "Stop the task if it runs longer
//     than ..." is off, so the task is never stopped for running too long;
//   * DisallowStartIfOnBatteries = false and StopIfGoingOnBatteries = false - it starts and
//     keeps running on battery power as well as on AC power;
//   * StartWhenAvailable = true, MultipleInstancesPolicy = IgnoreNew and a RestartOnFailure
//     policy (3 tries, 1 minute apart) so the app stays up;
//   * HighestAvailable so Task Scheduler starts the elevated GUI with "Run with highest
//     privileges" checked (the executable itself is declared requireAdministrator).
// Older builds used a HKCU\...\Run value; an existing value for this executable is migrated
// to a task and removed.
#ifndef PB_UI_STARTUP_H
#define PB_UI_STARTUP_H

#include <sddl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

// TRUE if another ProxyBridge GUI or CLI process (not us) is already running. Two instances
// would fight over the WinDivert driver and the local relay ports.
static BOOL AnotherInstanceRunning(void)
{
    DWORD self = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return FALSE;
    PROCESSENTRY32W pe; pe.dwSize = sizeof(pe);
    BOOL found = FALSE;
    if (Process32FirstW(snap, &pe))
    {
        do {
            if (pe.th32ProcessID == self) continue;
            if (_wcsicmp(pe.szExeFile, L"ProxyBridge.exe") == 0 ||
                _wcsicmp(pe.szExeFile, L"ProxyBridge_CLI.exe") == 0)
            { found = TRUE; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

// Task name. The installer/uninstaller also use "ProxyBridge" (schtasks /TN).
#define PB_STARTUP_TASK_NAME  L"ProxyBridge"
#define PB_STARTUP_TASK_ARG   L"--startup"
#define PB_STARTUP_MARK_KEY   L"Software\\ProxyBridge"
#define PB_STARTUP_MARK_VALUE L"StartupTaskExe"
#define PB_RUN_KEY            L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define PB_RUN_VALUE          L"ProxyBridge"

// Runs an executable hidden and returns its exit code (0 = success), or -1 when it could not
// be started / the command line did not fit.
static DWORD RunHidden(const wchar_t* exe, const wchar_t* args)
{
    wchar_t cmd[4096];
    if (_snwprintf_s(cmd, ARRAYSIZE(cmd), _TRUNCATE, L"\"%s\" %s", exe ? exe : L"", args ? args : L"") <= 0)
        return (DWORD)-1;
    STARTUPINFOW si; ZeroMemory(&si, sizeof(si)); si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi))
        return (DWORD)-1;
    WaitForSingleObject(pi.hProcess, 15000);
    DWORD code = (DWORD)-1; GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return code;
}

// Always run the copy in the Windows system directory: a schtasks.exe dropped next to the app
// (or in the current directory) must never be picked up by CreateProcess's search order.
static DWORD RunSchtasks(const wchar_t* args)
{
    wchar_t exe[MAX_PATH];
    UINT n = GetSystemDirectoryW(exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return (DWORD)-1;
    if (_snwprintf_s(exe + n, ARRAYSIZE(exe) - n, _TRUNCATE, L"\\schtasks.exe") <= 0) return (DWORD)-1;
    return RunHidden(exe, args);
}

// ---- legacy HKCU\...\Run entry ---------------------------------------------------------

static void StartupRemoveLegacyRun(void)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, PB_RUN_KEY, 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS)
    {
        RegDeleteValueW(k, PB_RUN_VALUE);
        RegCloseKey(k);
    }
}

// Reads the old "ProxyBridge" Run value. FALSE if there is none (or it is not a string).
static BOOL StartupReadLegacyRun(wchar_t* out, size_t cch)
{
    if (!out || cch < 2) return FALSE;
    out[0] = 0;
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, PB_RUN_KEY, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return FALSE;
    DWORD type = 0, cb = (DWORD)(cch * sizeof(wchar_t));
    LONG r = RegQueryValueExW(k, PB_RUN_VALUE, NULL, &type, (BYTE*)out, &cb);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return FALSE;
    out[cch - 1] = 0;
    if (type == REG_EXPAND_SZ)
    {
        wchar_t expanded[MAX_PATH * 2];
        DWORD n = ExpandEnvironmentStringsW(out, expanded, (DWORD)ARRAYSIZE(expanded));
        if (n > 0 && n <= ARRAYSIZE(expanded))
            lstrcpynW(out, expanded, (int)cch);
    }
    return out[0] != 0;
}

// ---- the task --------------------------------------------------------------------------

// Current user's SID, as a string ("S-1-5-21-..."), for the trigger and principal.
static BOOL StartupCurrentUserSid(wchar_t* out, size_t cch)
{
    if (!out || cch == 0) return FALSE;
    out[0] = 0;
    HANDLE tok = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return FALSE;
    BOOL ok = FALSE;
    DWORD need = 0;
    GetTokenInformation(tok, TokenUser, NULL, 0, &need);
    if (need)
    {
        TOKEN_USER* tu = (TOKEN_USER*)malloc(need);
        if (tu && GetTokenInformation(tok, TokenUser, tu, need, &need))
        {
            LPWSTR sid = NULL;
            if (ConvertSidToStringSidW(tu->User.Sid, &sid) && sid)
            {
                lstrcpynW(out, sid, (int)cch);
                ok = out[0] != 0;
                LocalFree(sid);
            }
        }
        free(tu);
    }
    CloseHandle(tok);
    return ok;
}

static void StartupXmlEscape(wchar_t* out, size_t cch, const wchar_t* in)
{
    if (!out || cch == 0) return;
    size_t o = 0;
    for (const wchar_t* p = in ? in : L""; *p && o + 1 < cch; p++)
    {
        const wchar_t* rep = NULL;
        switch (*p)
        {
        case L'&':  rep = L"&amp;";  break;
        case L'<':  rep = L"&lt;";   break;
        case L'>':  rep = L"&gt;";   break;
        case L'"':  rep = L"&quot;"; break;
        case L'\'': rep = L"&apos;"; break;
        }
        size_t rl = rep ? wcslen(rep) : 1;
        if (o + rl >= cch) break;
        if (rep) { memcpy(out + o, rep, rl * sizeof(wchar_t)); o += rl; }
        else out[o++] = *p;
    }
    out[o] = 0;
}

// Builds the Task Scheduler XML for the current user. Pure string work (no registry/process),
// so the tests can check the task properties that matter without touching the real scheduler.
//
// "exe"   = full path of ProxyBridge.exe
// "sid"   = current user's SID string
static BOOL StartupBuildTaskXml(wchar_t* out, size_t cch, const wchar_t* exe, const wchar_t* sid)
{
    if (!out || cch == 0) return FALSE;
    out[0] = 0;
    if (!exe || !exe[0] || !sid || !sid[0]) return FALSE;
    wchar_t exeX[1024], dirX[1024], sidX[256], dir[1024];
    lstrcpynW(dir, exe ? exe : L"", (int)ARRAYSIZE(dir));
    wchar_t* slash = wcsrchr(dir, L'\\');
    if (slash) *slash = 0;
    StartupXmlEscape(exeX, ARRAYSIZE(exeX), exe);
    StartupXmlEscape(dirX, ARRAYSIZE(dirX), dir);
    StartupXmlEscape(sidX, ARRAYSIZE(sidX), sid);

    // The UTF-16 declaration matches the BOM + wide characters StartupCreateTask writes.
    // version="1.2" is the oldest schema that has every element below; Windows 7 and newer
    // accept it. Task Scheduler validates the settings when the file is registered.
    int n = _snwprintf_s(out, cch, _TRUNCATE,
        L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\n"
        L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\n"
        L"  <Triggers>\n"
        L"    <LogonTrigger>\n"
        L"      <Enabled>true</Enabled>\n"
        L"      <UserId>%ls</UserId>\n"
        L"      <Delay>PT5S</Delay>\n"
        L"    </LogonTrigger>\n"
        L"  </Triggers>\n"
        L"  <Principals>\n"
        L"    <Principal id=\"Author\">\n"
        L"      <UserId>%ls</UserId>\n"
        L"      <LogonType>InteractiveToken</LogonType>\n"
        L"      <RunLevel>HighestAvailable</RunLevel>\n"
        L"    </Principal>\n"
        L"  </Principals>\n"
        L"  <Settings>\n"
        L"    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\n"
        L"    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\n"
        L"    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\n"
        L"    <AllowHardTerminate>true</AllowHardTerminate>\n"
        L"    <StartWhenAvailable>true</StartWhenAvailable>\n"
        L"    <RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>\n"
        L"    <IdleSettings>\n"
        L"      <StopOnIdleEnd>false</StopOnIdleEnd>\n"
        L"      <RestartOnIdle>false</RestartOnIdle>\n"
        L"    </IdleSettings>\n"
        L"    <AllowStartOnDemand>true</AllowStartOnDemand>\n"
        L"    <Enabled>true</Enabled>\n"
        L"    <Hidden>false</Hidden>\n"
        L"    <RunOnlyIfIdle>false</RunOnlyIfIdle>\n"
        L"    <WakeToRun>false</WakeToRun>\n"
        L"    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>\n"
        L"    <Priority>7</Priority>\n"
        L"    <RestartOnFailure>\n"
        L"      <Interval>PT1M</Interval>\n"
        L"      <Count>3</Count>\n"
        L"    </RestartOnFailure>\n"
        L"  </Settings>\n"
        L"  <Actions Context=\"Author\">\n"
        L"    <Exec>\n"
        L"      <Command>%ls</Command>\n"
        L"      <Arguments>%ls</Arguments>\n"
        L"      <WorkingDirectory>%ls</WorkingDirectory>\n"
        L"    </Exec>\n"
        L"  </Actions>\n"
        L"</Task>\n",
        sidX, sidX, exeX, PB_STARTUP_TASK_ARG, dirX);
    return n > 0;
}

// Creates (or refreshes) the task and remembers which executable it points at. This needs an
// elevated caller (the GUI manifest requires administrator), because the task is registered
// with highest privileges.
static BOOL StartupCreateTask(void)
{
    wchar_t exe[MAX_PATH] = L"";
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH)) return FALSE;
    wchar_t sid[192] = L"";
    if (!StartupCurrentUserSid(sid, ARRAYSIZE(sid))) return FALSE;
    wchar_t xml[8192] = L"";
    if (!StartupBuildTaskXml(xml, ARRAYSIZE(xml), exe, sid)) return FALSE;

    wchar_t tmp[MAX_PATH] = L"", file[MAX_PATH] = L"";
    if (!GetTempPathW(MAX_PATH, tmp)) return FALSE;
    if (_snwprintf_s(file, ARRAYSIZE(file), _TRUNCATE, L"%spbstartup_%lu.xml", tmp,
                    (unsigned long)GetCurrentProcessId()) <= 0) return FALSE;

    HANDLE h = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    static const BYTE bom[2] = { 0xFF, 0xFE };   // UTF-16LE: what the XML declaration says
    DWORD wrote = 0, len = (DWORD)(wcslen(xml) * sizeof(wchar_t));
    BOOL ok = WriteFile(h, bom, 2, &wrote, NULL) && wrote == 2 &&
              WriteFile(h, xml, len, &wrote, NULL) && wrote == len;
    CloseHandle(h);
    if (!ok) { DeleteFileW(file); return FALSE; }

    wchar_t args[1024];
    int n = _snwprintf_s(args, ARRAYSIZE(args), _TRUNCATE,
                         L"/Create /F /TN \"%s\" /XML \"%s\"", PB_STARTUP_TASK_NAME, file);
    DWORD rc = (n > 0) ? RunSchtasks(args) : (DWORD)-1;
    DeleteFileW(file);
    if (rc != 0) return FALSE;

    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, PB_STARTUP_MARK_KEY, 0, NULL, 0, KEY_SET_VALUE,
                        NULL, &k, NULL) == ERROR_SUCCESS)
    {
        RegSetValueExW(k, PB_STARTUP_MARK_VALUE, 0, REG_SZ, (const BYTE*)exe,
                       (DWORD)((wcslen(exe) + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
    }
    StartupRemoveLegacyRun();
    return TRUE;
}

static BOOL StartupTaskExists(void)
{
    wchar_t args[256];
    if (_snwprintf_s(args, ARRAYSIZE(args), _TRUNCATE,
                     L"/Query /TN \"%s\"", PB_STARTUP_TASK_NAME) <= 0) return FALSE;
    return RunSchtasks(args) == 0;
}

// TRUE when the recorded task path is this executable (so the task does not point at a
// previous install location after the program was moved).
static BOOL StartupTaskMatchesCurrentExe(void)
{
    wchar_t marker[MAX_PATH] = L"";
    DWORD cb = (DWORD)sizeof(marker), type = 0;
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, PB_STARTUP_MARK_KEY, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS)
        return FALSE;
    LONG r = RegQueryValueExW(k, PB_STARTUP_MARK_VALUE, NULL, &type, (BYTE*)marker, &cb);
    RegCloseKey(k);
    marker[ARRAYSIZE(marker) - 1] = 0;
    if (r != ERROR_SUCCESS || type != REG_SZ) return FALSE;
    wchar_t exe[MAX_PATH] = L"";
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH)) return FALSE;
    return _wcsicmp(marker, exe) == 0;
}

static BOOL StartupEnsureTask(void)
{
    if (StartupTaskExists() && StartupTaskMatchesCurrentExe()) return TRUE;
    return StartupCreateTask();
}

// Old builds stored a HKCU\...\Run value. Migrate an entry that points at THIS executable to
// the task, then remove it (the old entry would otherwise start a second copy at logon).
// Entries for other copies are left alone. FALSE when there was nothing to migrate.
static BOOL StartupMigrateLegacyRun(void)
{
    wchar_t run[MAX_PATH * 2] = L"";
    if (!StartupReadLegacyRun(run, ARRAYSIZE(run))) return FALSE;
    wchar_t exe[MAX_PATH] = L"";
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH)) return FALSE;
    if (!exe[0] || !StrStrCI(run, exe, wcslen(exe))) return FALSE;
    if (!StartupCreateTask()) return FALSE;   // keep the Run value if the task could not be made
    // Older builds always started hidden ("...\ProxyBridge.exe" --minimized); keep that
    // behavior by turning on the new option when the old command asked for it.
    if (StrStrCI(run, L"--minimized", 11)) PB_SetStartMinimized(TRUE);
    PB_SetStartWithWindows(TRUE);
    StartupRemoveLegacyRun();
    return TRUE;
}

static BOOL StartupIsEnabled(void) { return StartupTaskExists(); }

// Removes the task, the marker and any leftover Run value. Also used when the user turns the
// option off (no-op if the task is already gone).
static void StartupDeleteTask(void)
{
    wchar_t args[256];
    if (_snwprintf_s(args, ARRAYSIZE(args), _TRUNCATE,
                     L"/Delete /F /TN \"%s\"", PB_STARTUP_TASK_NAME) > 0)
        RunSchtasks(args);
    StartupRemoveLegacyRun();
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, PB_STARTUP_MARK_KEY, 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS)
    {
        RegDeleteValueW(k, PB_STARTUP_MARK_VALUE);
        RegCloseKey(k);
    }
}

#endif // PB_UI_STARTUP_H
