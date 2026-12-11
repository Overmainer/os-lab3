#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <atomic>
#include <thread>
#include <cstdarg>

#ifndef _WIN32
#include <signal.h>
#include <pthread.h>
#endif

#include "platform.h"
#include "shared.h"
#include "proclaunch.h"

static std::atomic<bool> g_stop{false};
static FILE *g_log = nullptr;

static void on_sigint() {
    g_stop = true;
}

// Вызывается ТОЛЬКО под замком shared_lock()
static void log_line(const char *fmt, ...) {
    if (!g_log) return;
    char tbuf[64];
    format_time(tbuf, sizeof(tbuf));
    fprintf(g_log, "[%s] [PID %lld] ", tbuf, static_cast<long long>(my_pid()));

    va_list args;
    va_start(args, fmt);
    vfprintf(g_log, fmt, args);
    va_end(args);

    fprintf(g_log, "\n");
    fflush(g_log);
}

static int run_copy(int copy_num) {
    shared_lock();
    log_line("start (copy %d)", copy_num);
    if (copy_num == 1) {
        shared_data()->counter += 10;
        log_line("exit (copy 1)");
        shared_unlock();
    } else {
        shared_data()->counter *= 2;
        shared_unlock();

        sleep_ms(2000);

        shared_lock();
        shared_data()->counter /= 2;
        log_line("exit (copy 2)");
        shared_unlock();
    }
    return 0;
}

static void timer_thread() {
    char self[1024];
    bool has_self = self_path(self, sizeof(self));

    pl_process child[2];
    bool running[2] = {false, false};

    int64_t start = mono_ms();
    int64_t next_300 = start + 300;
    int64_t next_1000 = start + 1000;
    int64_t next_3000 = start + 3000;

    while (!g_stop) {
        int64_t now = mono_ms();
        int64_t next_event = next_300;
        if (next_1000 < next_event) next_event = next_1000;
        if (next_3000 < next_event) next_event = next_3000;

        int64_t left = next_event - now;
        if (left > 0) {
            sleep_ms(static_cast<int>(left > 50 ? 50 : left));
            continue;
        }

        // Регулярно забираем завершившиеся копии, чтобы не было зомби
        for (int i = 0; i < 2; i++) {
            int code = 0;
            if (running[i] && pl_poll(&child[i], &code) != 0) {
                running[i] = false;
            }
        }

        bool is_leader = false;

        // 1. Тик 300 мс: инкремент и проверка ведущего
        if (now >= next_300) {
            next_300 += 300;
            shared_lock();
            SharedData *d = shared_data();
            d->counter += 1;
            int64_t cur = mono_ms();
            if (d->leader_pid == my_pid()) {
                d->leader_beat = cur;
            } else if (d->leader_pid == 0 || cur - d->leader_beat > 1000) {
                d->leader_pid = my_pid();
                d->leader_beat = cur;
                log_line("became the leader");
            }
            is_leader = (d->leader_pid == my_pid());
            shared_unlock();
        } else {
            shared_lock();
            is_leader = (shared_data()->leader_pid == my_pid());
            shared_unlock();
        }

        // 2. Тик 1 с: ведущий пишет счётчик в лог
        if (now >= next_1000) {
            next_1000 += 1000;
            if (is_leader) {
                shared_lock();
                log_line("counter = %lld", static_cast<long long>(shared_data()->counter));
                shared_unlock();
            }
        }

        // 3. Тик 3 с: ведущий запускает 2 копии
        if (now >= next_3000) {
            next_3000 += 3000;
            if (is_leader && has_self) {
                for (int i = 0; i < 2; i++) {
                    int code = 0;
                    if (running[i] && pl_poll(&child[i], &code) == 0) {
                        shared_lock();
                        log_line("copy %d (pid %lld) is still running, not started",
                                 i + 1, static_cast<long long>(child[i].pid));
                        shared_unlock();
                        continue;
                    }
                    const char *args[] = {self, i == 0 ? "--copy1" : "--copy2", nullptr};
                    if (pl_start(args, &child[i]) == 0) {
                        running[i] = true;
                    }
                }
            }
        }
    }

    // Освобождаем место ведущего при штатном выходе
    shared_lock();
    SharedData *d = shared_data();
    if (d->leader_pid == my_pid()) {
        d->leader_pid = 0;
        log_line("released leader role");
    }
    shared_unlock();

    // Дожидаемся завершения запущенных копий
    for (int i = 0; i < 2; i++) {
        if (running[i]) {
            int code = 0;
            pl_wait(&child[i], &code);
        }
    }
}

int main(int argc, char *argv[]) {
    if (!shared_open("lab3")) {
        fprintf(stderr, "Failed to open shared memory\n");
        return 1;
    }

    g_log = fopen("lab3.log", "a");
    if (!g_log) {
        shared_close();
        return 1;
    }

    // Проверка режима копии
    if (argc > 1) {
        int res = 0;
        if (strcmp(argv[1], "--copy1") == 0) {
            res = run_copy(1);
        } else if (strcmp(argv[1], "--copy2") == 0) {
            res = run_copy(2);
        }
        fclose(g_log);
        shared_close();
        return res;
    }

    // Основной процесс: запись о старте
    shared_lock();
    log_line("process started");
    shared_unlock();

#ifndef _WIN32
    sigset_t set, old;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    pthread_sigmask(SIG_BLOCK, &set, &old);
    std::thread t_thread(timer_thread);
    pthread_sigmask(SIG_SETMASK, &old, nullptr);
    setup_ctrl_c(on_sigint);
#else
    setup_ctrl_c(on_sigint);
    std::thread t_thread(timer_thread);
#endif

    printf("Running (PID %lld). Enter number to set counter, or 'q' to quit:\n",
           static_cast<long long>(my_pid()));

    char line[128];
    while (!g_stop && fgets(line, sizeof(line), stdin) != nullptr) {
        if (line[0] == 'q' || line[0] == 'Q') {
            g_stop = true;
            break;
        }
        char *endptr = nullptr;
        long long val = strtoll(line, &endptr, 10);
        if (endptr != line) {
            shared_lock();
            shared_data()->counter = val;
            log_line("counter manually set to %lld", val);
            shared_unlock();
        }
    }

    g_stop = true;
    if (t_thread.joinable()) {
        t_thread.join();
    }

    shared_lock();
    log_line("process exited");
    shared_unlock();

    fclose(g_log);
    shared_close();
    return 0;
}
