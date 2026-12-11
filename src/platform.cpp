#include "platform.h"
#include <cstdio>
#include <ctime>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static void (*g_ctrl_handler)() = nullptr;

static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT || ctrl_type == CTRL_CLOSE_EVENT) {
        if (g_ctrl_handler) g_ctrl_handler();
        CloseHandle(GetStdHandle(STD_INPUT_HANDLE));
        Sleep(3000);
        return TRUE;
    }
    return FALSE;
}

int64_t my_pid() {
    return static_cast<int64_t>(GetCurrentProcessId());
}

int64_t mono_ms() {
    return static_cast<int64_t>(GetTickCount64());
}

void sleep_ms(int ms) {
    if (ms > 0) Sleep(static_cast<DWORD>(ms));
}

void format_time(char *buf, size_t size) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    snprintf(buf, size, "%04u-%02u-%02u %02u:%02u:%02u.%03u",
             t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
}

bool self_path(char *buf, size_t size) {
    DWORD len = GetModuleFileNameA(NULL, buf, static_cast<DWORD>(size));
    return len > 0 && len < size;
}

void setup_ctrl_c(void (*handler)()) {
    g_ctrl_handler = handler;
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
}

#else
#include <unistd.h>
#include <signal.h>

static void (*g_ctrl_handler)() = nullptr;

static void posix_sigint_handler(int) {
    if (g_ctrl_handler) g_ctrl_handler();
}

int64_t my_pid() {
    return static_cast<int64_t>(getpid());
}

int64_t mono_ms() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

void sleep_ms(int ms) {
    if (ms <= 0) return;
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, nullptr);
}

void format_time(char *buf, size_t size) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    localtime_r(&ts.tv_sec, &tm);
    char date[32];
    strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", &tm);
    snprintf(buf, size, "%s.%03ld", date, ts.tv_nsec / 1000000);
}

bool self_path(char *buf, size_t size) {
    ssize_t len = readlink("/proc/self/exe", buf, size - 1);
    if (len <= 0 || static_cast<size_t>(len) >= size - 1) return false;
    buf[len] = '\0';
    return true;
}

void setup_ctrl_c(void (*handler)()) {
    g_ctrl_handler = handler;
    struct sigaction sa = {};
    sa.sa_handler = posix_sigint_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; // Без SA_RESTART, чтобы прерывать fgets
    sigaction(SIGINT, &sa, nullptr);
}
#endif
