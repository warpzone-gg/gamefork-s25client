/* Copyright (C) 2026 s25coop contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * s25coop.exe: the Windows counterpart of s25coop.sh. Started by the Warpzone launcher, it
 *  - checks that the original Settlers II Gold files (DATA + GFX) can be found and explains what is missing,
 *  - runs s25client.exe next to it (no console window) with the same arguments, its output going to
 *    %TEMP%\s25coop-last-run.log,
 *  - sends a fault report when the game exits with an error, but only if a file report-url (one URL)
 *    sits next to it; releases do not ship one (fire-and-forget, at most a few seconds; opt out:
 *    S25COOP_NO_REPORTS=1 or a file %USERPROFILE%\.local\share\s25coop\no-reports). No personal data: the home folder becomes ~, IPs x.x.x.x.
 * Returns the game's exit code. Build: x86_64-w64-mingw32-gcc -municode -mwindows -O2 ... -lwinhttp -lshlwapi
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <shlwapi.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static wchar_t g_dir[MAX_PATH];

static int hasS2(const wchar_t* dir)
{
    wchar_t p[MAX_PATH * 2];
    DWORD a, b;
    if(!dir || !*dir)
        return 0;
    swprintf(p, MAX_PATH * 2, L"%ls\\DATA", dir);
    a = GetFileAttributesW(p);
    swprintf(p, MAX_PATH * 2, L"%ls\\GFX", dir);
    b = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && b != INVALID_FILE_ATTRIBUTES
           && (b & FILE_ATTRIBUTE_DIRECTORY);
}

static int envHasS2(const wchar_t* name)
{
    wchar_t v[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(name, v, MAX_PATH);
    return n > 0 && n < MAX_PATH && hasS2(v);
}

static int userFile(wchar_t* out, size_t n, const wchar_t* rel)
{
    wchar_t home[MAX_PATH];
    DWORD len = GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH);
    if(len == 0 || len >= MAX_PATH)
        return 0;
    swprintf(out, n, L"%ls\\.local\\share\\s25coop%ls", home, rel);
    return 1;
}

/* Same order as RttrConfig::getGameDir */
static int findS2(void)
{
    wchar_t p[MAX_PATH * 2];
    if(envHasS2(L"RTTR_GAME_DIR") || hasS2(g_dir) || envHasS2(L"WARPZONE_DATA_S2_GOLD"))
        return 1;
    return userFile(p, MAX_PATH * 2, L"\\S2") && hasS2(p);
}

/* ---- fault reports ---- */

static char* readFile(const wchar_t* path, size_t* size)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    LARGE_INTEGER sz;
    char* buf;
    DWORD got = 0;
    if(h == INVALID_HANDLE_VALUE)
        return NULL;
    if(!GetFileSizeEx(h, &sz) || sz.QuadPart > 64 * 1024 * 1024)
    {
        CloseHandle(h);
        return NULL;
    }
    buf = malloc((size_t)sz.QuadPart + 1);
    if(buf && !ReadFile(h, buf, (DWORD)sz.QuadPart, &got, NULL))
        got = 0;
    CloseHandle(h);
    if(!buf)
        return NULL;
    buf[got] = 0;
    *size = got;
    return buf;
}

/* JSON string body of s (without quotes): the home folder becomes ~, IPv4 addresses x.x.x.x, control chars dropped */
static void jsonAppend(char* out, size_t cap, const char* s, const char* home)
{
    size_t o = strlen(out), homeLen = home ? strlen(home) : 0;
    char prev = 0;
    while(*s && o + 8 < cap)
    {
        if(homeLen && _strnicmp(s, home, homeLen) == 0)
        {
            out[o++] = '~';
            s += homeLen;
            prev = '~';
            continue;
        }
        if(*s >= '0' && *s <= '9' && !(prev >= '0' && prev <= '9') && prev != '.')
        {
            /* dotted quad? */
            const char* q = s;
            int parts = 0, digits = 0;
            while(1)
            {
                digits = 0;
                while(*q >= '0' && *q <= '9' && digits < 4)
                    q++, digits++;
                if(digits == 0 || digits > 3)
                    break;
                parts++;
                if(parts == 4 || *q != '.')
                    break;
                q++;
            }
            if(parts == 4 && digits > 0 && digits <= 3)
            {
                const char* x = "x.x.x.x";
                while(*x && o + 8 < cap)
                    out[o++] = *x++;
                s = q;
                prev = 'x';
                continue;
            }
        }
        unsigned char c = (unsigned char)*s++;
        prev = (char)c;
        if(c == '"' || c == '\\')
        {
            out[o++] = '\\';
            out[o++] = (char)c;
        } else if(c == '\n')
        {
            out[o++] = '\\';
            out[o++] = 'n';
        } else if(c == '\t')
            out[o++] = ' ';
        else if(c >= 0x20 && c < 0x80)
            out[o++] = (char)c;
        else if(c >= 0xC2 && c <= 0xF4)
        {
            /* keep a complete, valid UTF-8 sequence, anything else becomes '?' */
            int need = c < 0xE0 ? 1 : (c < 0xF0 ? 2 : 3), k;
            unsigned char b1 = (unsigned char)s[0];
            for(k = 0; k < need && ((unsigned char)s[k] & 0xC0) == 0x80; k++) {}
            /* no overlong forms, surrogates or values above U+10FFFF */
            if(k == need && !(c == 0xE0 && b1 < 0xA0) && !(c == 0xED && b1 > 0x9F) && !(c == 0xF0 && b1 < 0x90)
               && !(c == 0xF4 && b1 > 0x8F) && o + need + 1 + 8 < cap)
            {
                out[o++] = (char)c;
                for(k = 0; k < need; k++)
                    out[o++] = *s++;
            } else
                out[o++] = '?';
            prev = 0;
        } else if(c >= 0x80)
            out[o++] = '?';
    }
    out[o] = 0;
}

/* Replaces every occurrence of needle (case-insensitive, '\\' and '/' alike) in s by repl, in place;
   repl must not be longer than needle. */
static void scrubInPlace(char* s, const char* needle, const char* repl, int afterSeparator)
{
    size_t nl = needle ? strlen(needle) : 0, rl = strlen(repl);
    char *r = s, *w = s;
    if(nl < 2 || rl > nl)
        return;
    while(*r)
    {
        size_t i = 0;
        for(; i < nl && r[i]; i++)
        {
            char a = r[i], b = needle[i];
            if(a == '/')
                a = '\\';
            if(b == '/')
                b = '\\';
            if(a != b && !(a < 0x7F && b < 0x7F && (a | 0x20) == (b | 0x20) && ((a | 0x20) >= 'a' && (a | 0x20) <= 'z')))
                break;
        }
        if(i == nl && afterSeparator && !(w > s && (w[-1] == '\\' || w[-1] == '/')))
            i = 0;
        if(i == nl)
        {
            memcpy(w, repl, rl);
            w += rl;
            r += nl;
        } else
            *w++ = *r++;
    }
    *w = 0;
}

/* Removes the home folder and the user name from a whole text (before it is cut, so no half path survives) */
static void scrubPersonal(char* s)
{
    wchar_t wh[MAX_PATH];
    char buf[MAX_PATH * 3];
    DWORD len = GetEnvironmentVariableW(L"USERPROFILE", wh, MAX_PATH);
    if(len > 0 && len < MAX_PATH && WideCharToMultiByte(CP_UTF8, 0, wh, -1, buf, sizeof(buf), NULL, NULL))
        scrubInPlace(s, buf, "~", 0);
    len = GetEnvironmentVariableW(L"USERNAME", wh, MAX_PATH);
    if(len > 2 && len < MAX_PATH && WideCharToMultiByte(CP_UTF8, 0, wh, -1, buf, sizeof(buf), NULL, NULL))
        scrubInPlace(s, buf, "~u", 1);
}

static void report(const char* title, const char* detail)
{
    wchar_t path[MAX_PATH * 2], host[256], urlPath[2048];
    char *url, *ver, home[MAX_PATH * 3] = "", *body;
    size_t n;
    URL_COMPONENTSW uc;
    wchar_t wurl[2048];
    HINTERNET s = NULL, c = NULL, r = NULL;
    OSVERSIONINFOW osv;
    char os[64] = "Windows";
    if(GetEnvironmentVariableW(L"S25COOP_NO_REPORTS", path, 4) > 0)
        return;
    if(userFile(path, MAX_PATH * 2, L"\\no-reports") && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES)
        return;
    swprintf(path, MAX_PATH * 2, L"%ls\\report-url", g_dir);
    url = readFile(path, &n);
    if(!url)
        return;
    url[strcspn(url, "\r\n")] = 0;
    if(!*url || !MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 2048))
    {
        free(url);
        return;
    }
    free(url);
    swprintf(path, MAX_PATH * 2, L"%ls\\VERSION", g_dir);
    ver = readFile(path, &n);
    if(ver)
        ver[strcspn(ver, "\r\n")] = 0;
    {
        wchar_t wh[MAX_PATH];
        DWORD len = GetEnvironmentVariableW(L"USERPROFILE", wh, MAX_PATH);
        if(len > 0 && len < MAX_PATH)
            WideCharToMultiByte(CP_UTF8, 0, wh, -1, home, sizeof(home), NULL, NULL);
    }
    {
        /* GetVersionEx lies without a manifest; RtlGetVersion tells the truth */
        typedef LONG(WINAPI * RtlGetVersionFn)(OSVERSIONINFOW*);
        RtlGetVersionFn f = (RtlGetVersionFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
        osv.dwOSVersionInfoSize = sizeof(osv);
        if(f && f(&osv) == 0)
            snprintf(os, sizeof(os), "Windows %lu.%lu.%lu", osv.dwMajorVersion, osv.dwMinorVersion,
                     osv.dwBuildNumber);
        if(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version"))
            strcat(os, " (Wine)");
    }
    body = calloc(1, 16384);
    if(!body)
    {
        free(ver);
        return;
    }
    strcpy(body, "{\"kind\":\"bug\",\"title\":\"s25coop: ");
    {
        char t[121];
        snprintf(t, sizeof(t), "%s", title);
        jsonAppend(body, 16384, t, home);
    }
    strcat(body, "\",\"source\":\"s25coop ");
    jsonAppend(body, 16384, ver && *ver ? ver : "none", NULL);
    strcat(body, ", game, ");
    strcat(body, os);
    strcat(body, "\",\"detail\":\"");
    n = strlen(detail);
    jsonAppend(body, 16000, n > 3500 ? detail + n - 3500 : detail, home);
    strcat(body, "\"}");
    free(ver);

    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = urlPath;
    uc.dwUrlPathLength = 2048;
    if(WinHttpCrackUrl(wurl, 0, 0, &uc))
    {
        s = WinHttpOpen(L"s25coop", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS,
                        0);
        if(s)
        {
            WinHttpSetTimeouts(s, 2000, 2000, 2000, 2000);
            c = WinHttpConnect(s, host, uc.nPort, 0);
        }
        if(c)
            r = WinHttpOpenRequest(c, L"POST", urlPath, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                   uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
        if(r
           && WinHttpSendRequest(r, L"Content-Type: application/json\r\n", (DWORD)-1L, body, (DWORD)strlen(body),
                                 (DWORD)strlen(body), 0))
            WinHttpReceiveResponse(r, NULL);
        if(r)
            WinHttpCloseHandle(r);
        if(c)
            WinHttpCloseHandle(c);
        if(s)
            WinHttpCloseHandle(s);
    }
    free(body);
}

/* The command line after argv[0] */
static const wchar_t* argsAfterProgram(const wchar_t* cl)
{
    if(*cl == L'"')
    {
        cl++;
        while(*cl && *cl != L'"')
            cl++;
        if(*cl)
            cl++;
    } else
        while(*cl && *cl != L' ' && *cl != L'\t')
            cl++;
    while(*cl == L' ' || *cl == L'\t')
        cl++;
    return cl;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show)
{
    wchar_t exe[MAX_PATH * 2], logPath[MAX_PATH * 2], tmp[MAX_PATH], *cmdLine;
    const wchar_t* args;
    SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    HANDLE logFile, job;
    DWORD rc = 1;
    size_t len;
    (void)inst, (void)prev, (void)cmd, (void)show;

    GetModuleFileNameW(NULL, g_dir, MAX_PATH);
    PathRemoveFileSpecW(g_dir);

    if(!findS2())
    {
        wchar_t msg[MAX_PATH * 4];
        DWORD r = ExpandEnvironmentStringsW(
             L"The files of the original Settlers II Gold Edition are missing.\n\n"
             L"Install The Settlers II Gold Edition (for example from GOG.com) and let the Warpzone launcher "
             L"find it, or copy its DATA and GFX folders into\n%USERPROFILE%\\.local\\share\\s25coop\\S2",
             msg, MAX_PATH * 4);
        if(r == 0 || r > MAX_PATH * 4)
            wcscpy(msg, L"The files of the original Settlers II Gold Edition are missing.");
        MessageBoxW(NULL, msg, L"The Settlers II: Coop", MB_OK | MB_ICONINFORMATION);
        return 1;
    }

    swprintf(exe, MAX_PATH * 2, L"%ls\\s25client.exe", g_dir);
    args = argsAfterProgram(GetCommandLineW());
    len = wcslen(exe) + wcslen(args) + 8;
    cmdLine = malloc(len * sizeof(wchar_t));
    if(!cmdLine)
        return 1;
    swprintf(cmdLine, len, L"\"%ls\" %ls", exe, args);

    if(!GetTempPathW(MAX_PATH, tmp))
        wcscpy(tmp, g_dir);
    swprintf(logPath, MAX_PATH * 2, L"%ls\\s25coop-last-run.log", tmp);
    logFile = CreateFileW(logPath, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if(logFile == INVALID_HANDLE_VALUE)
    {
        /* another copy is running and holds the log: use our own file, never read theirs */
        swprintf(logPath, MAX_PATH * 2, L"%ls\\s25coop-last-run-%lu.log", tmp, (unsigned long)GetCurrentProcessId());
        logFile =
          CreateFileW(logPath, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    }
    /* the game ends with us: when the launcher kills s25coop.exe, the job closes and takes s25client.exe along */
    job = CreateJobObjectW(NULL, NULL);
    if(job)
    {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li;
        memset(&li, 0, sizeof(li));
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof(li));
    }

    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if(logFile != INVALID_HANDLE_VALUE)
    {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = logFile;
        si.hStdError = logFile;
    }
    if(!CreateProcessW(exe, cmdLine, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, g_dir, &si, &pi))
    {
        char detail[256];
        DWORD err = GetLastError();
        snprintf(detail, sizeof(detail), "CreateProcess(s25client.exe) failed with error %lu", err);
        MessageBoxW(NULL, L"s25client.exe could not be started. Reinstall the game in the Warpzone launcher.",
                    L"The Settlers II: Coop", MB_OK | MB_ICONERROR);
        report("could not start s25client.exe", detail);
        return 1;
    }
    if(job)
        AssignProcessToJobObject(job, pi.hProcess);
    if(ResumeThread(pi.hThread) == (DWORD)-1)
    {
        TerminateProcess(pi.hProcess, 1);
        report("could not resume s25client.exe", "ResumeThread failed");
        return 1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if(logFile != INVALID_HANDLE_VALUE)
        CloseHandle(logFile);

    /* 0: normal end. 0x40010004 (DBG_TERMINATE_PROCESS) and 0xC000013A (STATUS_CONTROL_C_EXIT: Ctrl+C or the
       session ending) are not faults; everything else (crash handler exit 1 with a backtrace, unhandled exception
       codes) is reported. Without our own log nothing is read. */
    if(rc != 0 && rc != 0x40010004 && rc != 0xC000013A)
    {
        size_t n = 0;
        char* out = logFile != INVALID_HANDLE_VALUE ? readFile(logPath, &n) : NULL;
        if(out)
        {
            /* NUL bytes (UTF-16 output of some Windows component) would end the text early */
            size_t i, j = 0;
            for(i = 0; i < n; i++)
                if(out[i])
                    out[j++] = out[i];
            out[j] = 0;
            scrubPersonal(out);
            n = strlen(out);
        }
        char title[160], first[101] = "", *detail;
        if(out)
        {
            /* first line mentioning an error, like s25coop.sh */
            char* line = out;
            while(line && *line)
            {
                char* end = strchr(line, '\n');
                size_t l = end ? (size_t)(end - line) : strlen(line);
                char tmpLine[512];
                snprintf(tmpLine, sizeof(tmpLine), "%.*s", (int)(l < 511 ? l : 511), line);
                if(StrStrIA(tmpLine, "error") || StrStrIA(tmpLine, "exception") || StrStrIA(tmpLine, "crash")
                   || StrStrIA(tmpLine, "fail"))
                {
                    snprintf(first, sizeof(first), "%.100s", tmpLine);
                    first[strcspn(first, "\r")] = 0;
                    break;
                }
                line = end ? end + 1 : NULL;
            }
        }
        snprintf(title, sizeof(title), (rc > 0xFFFF ? "game exited with 0x%lX%s%s" : "game exited with %lu%s%s"),
                 (unsigned long)rc, *first ? ": " : "", first);
        detail = malloc(4000);
        if(detail)
        {
            snprintf(detail, 4000, "exit: 0x%lX\n\n--- output (tail)\n%s", (unsigned long)rc,
                     out ? (n > 3400 ? out + n - 3400 : out) : "(no output)");
            report(title, detail);
            free(detail);
        }
        free(out);
    }
    free(cmdLine);
    if(job)
        CloseHandle(job);
    return (int)rc;
}
