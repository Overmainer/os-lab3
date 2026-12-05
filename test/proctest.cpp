#include "proclaunch.h"
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iostream>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static void sleep_ms(int ms) {
    Sleep(static_cast<DWORD>(ms));
}
#else
static void sleep_ms(int ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, nullptr);
}
#endif

int main(int argc, char *argv[]) {
    /* Режим дочернего процесса */
    if (argc >= 4 && std::strcmp(argv[1], "--child") == 0) {
        int code = std::atoi(argv[2]);
        int ms = std::atoi(argv[3]);

        /* Для теста 3: проверяем, что аргумент с пробелами и кавычками дошёл без искажений */
        if (argc >= 5) {
            if (std::strcmp(argv[4], "hello \"big\" world\\") != 0) {
                return 99;
            }
        }

        if (ms > 0) {
            sleep_ms(ms);
        }
        return code;
    }

#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    const char *self = argv[0];
    int failed = 0;

    /* Тест 1: Ребёнок на 1 с, код 42; родитель в цикле вызывает pl_poll и спит по 100 мс */
    {
        const char *args[] = {self, "--child", "42", "1000", nullptr};
        pl_process proc{};
        int code = 0;
        int iterations = 0;

        if (pl_start(args, &proc) == 0) {
            while (pl_poll(&proc, &code) == 0) {
                ++iterations;
                sleep_ms(100);
            }
        }

        if (iterations > 3 && code == 42) {
            std::cout << "[ OK ] Тест 1: итераций = " << iterations << ", код = " << code << "\n";
        } else {
            std::cout << "[ FAIL ] Тест 1: итераций = " << iterations << ", код = " << code << "\n";
            ++failed;
        }
    }

    /* Тест 2: Ребёнок на 0.3 с, код 7; pl_wait */
    {
        const char *args[] = {self, "--child", "7", "300", nullptr};
        pl_process proc{};
        int code = 0;

        int res_start = pl_start(args, &proc);
        int res_wait = (res_start == 0) ? pl_wait(&proc, &code) : -1;

        if (res_start == 0 && res_wait == 0 && code == 7) {
            std::cout << "[ OK ] Тест 2: код = " << code << "\n";
        } else {
            std::cout << "[ FAIL ] Тест 2: код = " << code << "\n";
            ++failed;
        }
    }

    /* Тест 3: Аргумент hello "big" world\ */
    {
        const char *args[] = {self, "--child", "0", "0", "hello \"big\" world\\", nullptr};
        pl_process proc{};
        int code = -1;

        if (pl_start(args, &proc) == 0 && pl_wait(&proc, &code) == 0 && code == 0) {
            std::cout << "[ OK ] Тест 3: аргумент передан без искажений\n";
        } else {
            std::cout << "[ FAIL ] Тест 3: ошибка передачи аргумента (код = " << code << ")\n";
            ++failed;
        }
    }

    /* Тест 4: Запуск no_such_program_12345 */
    {
        const char *args[] = {"no_such_program_12345", nullptr};
        pl_process proc{};

        if (pl_start(args, &proc) == -1) {
            std::cout << "[ OK ] Тест 4: pl_start вернула -1\n";
        } else {
            std::cout << "[ FAIL ] Тест 4: pl_start не вернула -1\n";
            int code = 0;
            pl_wait(&proc, &code);
            ++failed;
        }
    }

    /* Тест 5: Ребёнок с кодом 300 (Linux: 44, Windows: 300) */
    {
        const char *args[] = {self, "--child", "300", "0", nullptr};
        pl_process proc{};
        int code = 0;

#ifdef _WIN32
        const int expected = 300;
#else
        const int expected = 44;
#endif

        if (pl_start(args, &proc) == 0 && pl_wait(&proc, &code) == 0 && code == expected) {
            std::cout << "[ OK ] Тест 5: код = " << code << "\n";
        } else {
            std::cout << "[ FAIL ] Тест 5: получен код = " << code << ", ожидался = " << expected << "\n";
            ++failed;
        }
    }

    return failed == 0 ? 0 : 1;
}
