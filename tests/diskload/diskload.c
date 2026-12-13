/*
 * diskload.c - a test load for the disk-latency oracle (docs/ORACLE.md, "Disk latency at
 * light load"): a fixed, light rate of small unbuffered I/Os, each one timed by this program.
 *
 *   diskload.exe [seconds] [rate] [mode]
 *     seconds  how long to run, default 60, at most 600
 *     rate     I/Os per second, default 50, 1 to 2000
 *     mode     read (default): 4 KiB reads at random offsets
 *              mix: alternately a 4 KiB read and a 4 KiB write-through write
 *
 * It works on one 256 MiB file it creates in %TEMP% (so on the system disk) and deletes at
 * the end. Every I/O bypasses the file cache (FILE_FLAG_NO_BUFFERING), so each one reaches
 * the disk, and FILE_FLAG_WRITE_THROUGH makes each write wait for the device. One I/O is
 * in flight at a time (queue depth 1).
 *
 * Output, one line per second, then a summary (times UTC, latencies in ms):
 *   2026-11-28T18:00:01Z reads 25 mean 0.081 max 0.210 writes 25 mean 0.950 max 1.400
 * These are application-side latencies, measured around each ReadFile/WriteFile with
 * QueryPerformanceCounter. They include the file system and any filter driver (antivirus)
 * above the disk, so the disk's own counter (\PhysicalDisk Avg. Disk sec/Transfer, timed
 * below the file system by the partition manager) should be the same or a little lower.
 * That is what makes this a third, independent source: it does not read any counter.
 *
 * C note: FILE_FLAG_NO_BUFFERING needs the buffer, the size and the file offset to be
 * multiples of the disk's sector size. A buffer from VirtualAlloc starts on a 4096-byte
 * page, and 4096 is a multiple of every common sector size (512 and 4096).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>

#define IO_BYTES 4096u
#define FILE_BYTES (256ull * 1024u * 1024u)
#define BLOCKS (FILE_BYTES / IO_BYTES)

typedef struct stat_s {
    unsigned long count;
    double sum_ms;
    double max_ms;
} stat_s;

static void stat_add(stat_s *s, double ms)
{
    s->count++;
    s->sum_ms += ms;
    if (ms > s->max_ms) {
        s->max_ms = ms;
    }
}

static double stat_mean(const stat_s *s)
{
    return s->count > 0 ? s->sum_ms / (double)s->count : 0.0;
}

/* xorshift64: a small, fast pseudo-random generator; quality does not matter here. */
static unsigned long long next_rand(unsigned long long *x)
{
    *x ^= *x << 13;
    *x ^= *x >> 7;
    *x ^= *x << 17;
    return *x;
}

static void utc_now(char *buf, size_t cap)
{
    SYSTEMTIME t;
    GetSystemTime(&t);
    (void)_snprintf_s(buf, cap, _TRUNCATE, "%04u-%02u-%02uT%02u:%02u:%02uZ", (unsigned)t.wYear, (unsigned)t.wMonth,
                      (unsigned)t.wDay, (unsigned)t.wHour, (unsigned)t.wMinute, (unsigned)t.wSecond);
}

/* Fill the file once with buffered writes, so reads later hit allocated blocks. */
static int create_file(const wchar_t *path, unsigned char *buf)
{
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
    unsigned long long done = 0;
    if (h == INVALID_HANDLE_VALUE) {
        return 0;
    }
    while (done < FILE_BYTES) {
        DWORD wrote = 0;
        if (!WriteFile(h, buf, 1024u * 1024u, &wrote, NULL) || wrote == 0) {
            CloseHandle(h);
            return 0;
        }
        done += wrote;
    }
    (void)FlushFileBuffers(h);
    CloseHandle(h);
    return 1;
}

int main(int argc, char **argv)
{
    unsigned long seconds = argc > 1 ? strtoul(argv[1], NULL, 10) : 60ul;
    unsigned long rate = argc > 2 ? strtoul(argv[2], NULL, 10) : 50ul;
    int mix = argc > 3 && strcmp(argv[3], "mix") == 0;
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    unsigned char *buf;
    HANDLE h;
    LARGE_INTEGER freq, start, now;
    unsigned long long seed = 0x9E3779B97F4A7C15ull ^ GetTickCount64();
    unsigned long long n = 0, total_ios;
    stat_s sec_r, sec_w, all_r, all_w;
    unsigned long current_second = 0;
    char stamp[32];

    if (seconds == 0 || seconds > 600) seconds = 60;
    if (rate == 0 || rate > 2000) rate = 50;
    total_ios = (unsigned long long)seconds * rate;

    DWORD dn = GetTempPathW(MAX_PATH, dir);
    if (dn == 0 || dn >= MAX_PATH || _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%lsdiskload-%lu.tmp", dir,
                                                  (unsigned long)GetCurrentProcessId()) < 0) {
        (void)fprintf(stderr, "no temp path\n");
        return 2;
    }
    buf = VirtualAlloc(NULL, 1024u * 1024u, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (buf == NULL) {
        return 2;
    }
    memset(buf, 0x5A, 1024u * 1024u);
    (void)printf("file %ls, %lu s, %lu I/O per second, mode %s\n", path, seconds, rate, mix ? "mix" : "read");
    if (!create_file(path, buf)) {
        (void)fprintf(stderr, "could not create the file (error %lu)\n", GetLastError());
        return 3;
    }
    h = CreateFileW(path, (DWORD)GENERIC_READ | (mix ? (DWORD)GENERIC_WRITE : (DWORD)0), 0, NULL, OPEN_EXISTING,
                    (DWORD)FILE_FLAG_NO_BUFFERING | (mix ? (DWORD)FILE_FLAG_WRITE_THROUGH : (DWORD)0), NULL);
    if (h == INVALID_HANDLE_VALUE) {
        (void)fprintf(stderr, "could not open the file unbuffered (error %lu)\n", GetLastError());
        (void)DeleteFileW(path);
        return 3;
    }
    memset(&sec_r, 0, sizeof sec_r);
    memset(&sec_w, 0, sizeof sec_w);
    all_r = sec_r;
    all_w = sec_w;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    for (n = 0; n < total_ios; n++) {
        /* Pace: I/O number n is due at n / rate seconds after the start. */
        double due = (double)n / (double)rate, t = 0.0;
        LARGE_INTEGER a, b;
        LARGE_INTEGER off;
        DWORD moved = 0;
        BOOL ok;
        int is_write = mix && (n % 2u) == 1u;
        for (;;) {
            QueryPerformanceCounter(&now);
            t = (double)(now.QuadPart - start.QuadPart) / (double)freq.QuadPart;
            if (t >= due) break;
            Sleep((DWORD)((due - t) * 1000.0)); /* 0 when under 1 ms is left: just yields */
        }
        if ((unsigned long)t != current_second) {
            utc_now(stamp, sizeof stamp);
            (void)printf("%s reads %lu mean %.3f max %.3f writes %lu mean %.3f max %.3f\n", stamp, sec_r.count,
                         stat_mean(&sec_r), sec_r.max_ms, sec_w.count, stat_mean(&sec_w), sec_w.max_ms);
            (void)fflush(stdout);
            memset(&sec_r, 0, sizeof sec_r);
            memset(&sec_w, 0, sizeof sec_w);
            current_second = (unsigned long)t;
        }
        off.QuadPart = (LONGLONG)((next_rand(&seed) % BLOCKS) * IO_BYTES);
        if (!SetFilePointerEx(h, off, NULL, FILE_BEGIN)) {
            break;
        }
        QueryPerformanceCounter(&a);
        ok = is_write ? WriteFile(h, buf, IO_BYTES, &moved, NULL) : ReadFile(h, buf, IO_BYTES, &moved, NULL);
        QueryPerformanceCounter(&b);
        if (!ok || moved != IO_BYTES) {
            (void)fprintf(stderr, "I/O failed (error %lu)\n", GetLastError());
            break;
        }
        {
            double ms = (double)(b.QuadPart - a.QuadPart) * 1000.0 / (double)freq.QuadPart;
            stat_add(is_write ? &sec_w : &sec_r, ms);
            stat_add(is_write ? &all_w : &all_r, ms);
        }
    }
    CloseHandle(h);
    (void)DeleteFileW(path);
    (void)VirtualFree(buf, 0, MEM_RELEASE);
    (void)printf("summary reads %lu mean %.3f max %.3f writes %lu mean %.3f max %.3f\n", all_r.count,
                 stat_mean(&all_r), all_r.max_ms, all_w.count, stat_mean(&all_w), all_w.max_ms);
    return n == total_ios ? 0 : 1;
}
