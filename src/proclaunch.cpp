#include "proclaunch.h"
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace {

std::string build_command_line(const char *const argv[]) {
    std::string cmd;

    for (std::size_t i = 0; argv[i] != nullptr; ++i) {
        std::string arg = argv[i];
        bool need_quotes = arg.empty() || arg.find_first_of(" \t\n\v\"") != std::string::npos;

        if (i > 0) {
            cmd.push_back(' ');
        }
        if (need_quotes) {
            cmd.push_back('"');
        }

        std::size_t backslashes = 0;
        for (char ch : arg) {
            if (ch == '\\') {
                ++backslashes;
            } else if (ch == '"') {
                cmd.append(backslashes * 2 + 1, '\\');
                cmd.push_back('"');
                backslashes = 0;
            } else {
                cmd.append(backslashes, '\\');
                cmd.push_back(ch);
                backslashes = 0;
            }
        }

        cmd.append(need_quotes ? backslashes * 2 : backslashes, '\\');
        if (need_quotes) {
            cmd.push_back('"');
        }
    }

    return cmd;
}

} // namespace

int pl_start(const char *const argv[], pl_process *proc) {
    if (!argv || !argv[0] || !proc) {
        return -1;
    }

    std::string cmd_str = build_command_line(argv);
    std::vector<char> cmd(cmd_str.begin(), cmd_str.end());
    cmd.push_back('\0');

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));

    if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        return -1;
    }

    CloseHandle(pi.hThread);
    proc->handle = reinterpret_cast<intptr_t>(pi.hProcess);
    proc->pid = static_cast<long>(pi.dwProcessId);
    return 0;
}

int pl_wait(pl_process *proc, int *exit_code) {
    if (!proc || !proc->handle) {
        return -1;
    }

    HANDLE h = reinterpret_cast<HANDLE>(proc->handle);
    if (WaitForSingleObject(h, INFINITE) != WAIT_OBJECT_0) {
        return -1;
    }

    DWORD code = 0;
    BOOL ok = GetExitCodeProcess(h, &code);
    CloseHandle(h);
    proc->handle = 0;

    if (!ok) {
        return -1;
    }
    if (exit_code) {
        *exit_code = static_cast<int>(code);
    }
    return 0;
}

int pl_poll(pl_process *proc, int *exit_code) {
    if (!proc || !proc->handle) {
        return -1;
    }

    HANDLE h = reinterpret_cast<HANDLE>(proc->handle);
    DWORD res = WaitForSingleObject(h, 0);

    if (res == WAIT_TIMEOUT) {
        return 0;
    }
    if (res != WAIT_OBJECT_0) {
        return -1;
    }

    DWORD code = 0;
    BOOL ok = GetExitCodeProcess(h, &code);
    CloseHandle(h);
    proc->handle = 0;

    if (!ok) {
        return -1;
    }
    if (exit_code) {
        *exit_code = static_cast<int>(code);
    }
    return 1;
}

#else /* POSIX (Linux) */

#include <cerrno>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

int decode_status(int status) {
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) {
        return 128 + WTERMSIG(status);
    }
    return -1;
}

} // namespace

int pl_start(const char *const argv[], pl_process *proc) {
    if (!argv || !argv[0] || !proc) {
        return -1;
    }

    int pipefd[2];
    if (pipe(pipefd) < 0) {
        return -1;
    }

    if (fcntl(pipefd[1], F_SETFD, FD_CLOEXEC) < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }

    if (pid == 0) {
        close(pipefd[0]);
        execvp(argv[0], const_cast<char *const *>(argv));
        int err = errno;
        ssize_t ignored = write(pipefd[1], &err, sizeof(err));
        (void)ignored;
        close(pipefd[1]);
        _exit(127);
    }

    close(pipefd[1]);
    int child_err = 0;
    ssize_t n = 0;
    do {
        n = read(pipefd[0], &child_err, sizeof(child_err));
    } while (n < 0 && errno == EINTR);
    close(pipefd[0]);

    if (n > 0) {
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        errno = child_err;
        return -1;
    }

    proc->handle = 0;
    proc->pid = static_cast<long>(pid);
    return 0;
}

int pl_wait(pl_process *proc, int *exit_code) {
    if (!proc || proc->pid <= 0) {
        return -1;
    }

    int status = 0;
    pid_t res = 0;
    do {
        res = waitpid(static_cast<pid_t>(proc->pid), &status, 0);
    } while (res < 0 && errno == EINTR);

    if (res < 0) {
        return -1;
    }

    proc->pid = -1;
    if (exit_code) {
        *exit_code = decode_status(status);
    }
    return 0;
}

int pl_poll(pl_process *proc, int *exit_code) {
    if (!proc || proc->pid <= 0) {
        return -1;
    }

    int status = 0;
    pid_t res = 0;
    do {
        res = waitpid(static_cast<pid_t>(proc->pid), &status, WNOHANG);
    } while (res < 0 && errno == EINTR);

    if (res == 0) {
        return 0;
    }
    if (res < 0) {
        return -1;
    }

    proc->pid = -1;
    if (exit_code) {
        *exit_code = decode_status(status);
    }
    return 1;
}

#endif
