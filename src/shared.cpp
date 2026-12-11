#include "shared.h"
#include <cstring>
#include <cstdio>

static constexpr uint32_t MAGIC = 0x4C414233; // "LAB3"
static SharedData *g_data = nullptr;

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HANDLE g_mutex = NULL;
static HANDLE g_mapping = NULL;

bool shared_open(const char *name) {
    char mutex_name[128];
    char shm_name[128];
    snprintf(mutex_name, sizeof(mutex_name), "Local\\%s_mutex", name);
    snprintf(shm_name, sizeof(shm_name), "Local\\%s_shm", name);

    g_mutex = CreateMutexA(NULL, FALSE, mutex_name);
    if (!g_mutex) return false;

    WaitForSingleObject(g_mutex, INFINITE);

    g_mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                   0, sizeof(SharedData), shm_name);
    if (!g_mapping) {
        ReleaseMutex(g_mutex);
        CloseHandle(g_mutex);
        return false;
    }

    g_data = static_cast<SharedData *>(MapViewOfFile(g_mapping, FILE_MAP_ALL_ACCESS,
                                                       0, 0, sizeof(SharedData)));
    if (!g_data) {
        ReleaseMutex(g_mutex);
        CloseHandle(g_mapping);
        CloseHandle(g_mutex);
        return false;
    }

    if (g_data->magic != MAGIC) {
        memset(g_data, 0, sizeof(*g_data));
        g_data->magic = MAGIC;
    }
    g_data->attached++;
    ReleaseMutex(g_mutex);
    return true;
}

void shared_lock() {
    if (g_mutex) WaitForSingleObject(g_mutex, INFINITE);
}

void shared_unlock() {
    if (g_mutex) ReleaseMutex(g_mutex);
}

void shared_close() {
    if (!g_data) return;
    shared_lock();
    g_data->attached--;
    shared_unlock();

    UnmapViewOfFile(g_data);
    g_data = nullptr;
    if (g_mapping) { CloseHandle(g_mapping); g_mapping = NULL; }
    if (g_mutex) { CloseHandle(g_mutex); g_mutex = NULL; }
}

#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <semaphore.h>
#include <unistd.h>

static sem_t *g_sem = SEM_FAILED;
static char g_shm_name[128];

bool shared_open(const char *name) {
    char sem_name[128];
    snprintf(sem_name, sizeof(sem_name), "/%s_sem", name);
    snprintf(g_shm_name, sizeof(g_shm_name), "/%s_shm", name);

    g_sem = sem_open(sem_name, O_CREAT, 0600, 1);
    if (g_sem == SEM_FAILED) return false;

    sem_wait(g_sem);

    int fd = shm_open(g_shm_name, O_CREAT | O_RDWR, 0600);
    if (fd < 0) {
        sem_post(g_sem);
        sem_close(g_sem);
        return false;
    }

    if (ftruncate(fd, sizeof(SharedData)) != 0) {
        close(fd);
        sem_post(g_sem);
        sem_close(g_sem);
        return false;
    }

    g_data = static_cast<SharedData *>(mmap(NULL, sizeof(SharedData),
                                            PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
    close(fd);

    if (g_data == MAP_FAILED) {
        g_data = nullptr;
        sem_post(g_sem);
        sem_close(g_sem);
        return false;
    }

    if (g_data->magic != MAGIC) {
        memset(g_data, 0, sizeof(*g_data));
        g_data->magic = MAGIC;
    }
    g_data->attached++;
    sem_post(g_sem);
    return true;
}

void shared_lock() {
    if (g_sem != SEM_FAILED) sem_wait(g_sem);
}

void shared_unlock() {
    if (g_sem != SEM_FAILED) sem_post(g_sem);
}

void shared_close() {
    if (!g_data) return;
    shared_lock();
    g_data->attached--;
    bool is_last = (g_data->attached <= 0);
    if (is_last) {
        shm_unlink(g_shm_name);
    }
    shared_unlock();

    munmap(g_data, sizeof(SharedData));
    g_data = nullptr;
    if (g_sem != SEM_FAILED) {
        sem_close(g_sem);
        g_sem = SEM_FAILED;
    }
}
#endif

SharedData *shared_data() {
    return g_data;
}
