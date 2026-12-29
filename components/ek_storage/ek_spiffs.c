#include "sdkconfig.h"
#include "ek_spiffs.h"
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_spiffs.h"

#define FS_LABEL "storage"
#define FS_MOUNT "/storage"

static atomic_flag fs_busy = ATOMIC_FLAG_INIT;
static bool mounted;

static esp_err_t finish(esp_err_t err)
{
    atomic_flag_clear(&fs_busy);
    return err;
}

esp_err_t ek_spiffs_mount(void)
{
    if (atomic_flag_test_and_set(&fs_busy)) return ESP_ERR_INVALID_STATE;
    if (mounted || esp_spiffs_mounted(FS_LABEL)) return finish(ESP_ERR_INVALID_STATE);
    const esp_vfs_spiffs_conf_t cfg = {
        .base_path = FS_MOUNT,
        .partition_label = FS_LABEL,
        .max_files = 4,
        .format_if_mount_failed = false,
    };
    esp_err_t err = esp_vfs_spiffs_register(&cfg);
    if (err == ESP_OK) mounted = true;
    return finish(err);
}

esp_err_t ek_spiffs_unmount(void)
{
    if (atomic_flag_test_and_set(&fs_busy)) return ESP_ERR_INVALID_STATE;
    if (!mounted) return finish(ESP_ERR_INVALID_STATE);
    esp_err_t err = esp_vfs_spiffs_unregister(FS_LABEL);
    if (err == ESP_OK) mounted = false;
    return finish(err);
}

esp_err_t ek_spiffs_info(size_t *total, size_t *used)
{
    if (!total || !used || total == used) return ESP_ERR_INVALID_ARG;
    if (atomic_flag_test_and_set(&fs_busy)) return ESP_ERR_INVALID_STATE;
    if (!mounted) return finish(ESP_ERR_INVALID_STATE);
    return finish(esp_spiffs_info(FS_LABEL, total, used));
}

static esp_err_t io_error(int code)
{
    if (code == ENOENT) return ESP_ERR_NOT_FOUND;
    if (code == EEXIST || code == EROFS || code == EACCES) return ESP_ERR_NOT_ALLOWED;
    if (code == ENOMEM) return ESP_ERR_NO_MEM;
    if (code == ENOSPC || code == EFBIG) return ESP_ERR_INVALID_SIZE;
    return ESP_FAIL;
}

static esp_err_t open_file(const char *name, int flags, int *fd)
{
    if (!mounted) return ESP_ERR_INVALID_STATE;
    if (!name || !*name) return ESP_ERR_INVALID_ARG;
    const size_t n = strnlen(name, CONFIG_SPIFFS_OBJ_NAME_LEN);
    // SPIFFS 内部存储的名称还有一个前导 '/' 和末尾的 NUL。
    if (n + 2 > CONFIG_SPIFFS_OBJ_NAME_LEN || strpbrk(name, "/\\") ||
        !strcmp(name, ".") || !strcmp(name, "..")) return ESP_ERR_INVALID_ARG;
    char path[sizeof(FS_MOUNT) + CONFIG_SPIFFS_OBJ_NAME_LEN] = FS_MOUNT "/";
    memcpy(path + sizeof(FS_MOUNT), name, n + 1);
    *fd = open(path, flags, 0600);
    return *fd >= 0 ? ESP_OK : io_error(errno);
}

static esp_err_t file_size(int fd, size_t *size)
{
    struct stat st;
    if (fstat(fd, &st) < 0) return io_error(errno);
    if ((uint64_t)st.st_size > INT32_MAX) return ESP_FAIL;
    *size = (size_t)st.st_size;
    return ESP_OK;
}

static esp_err_t close_file(int fd, esp_err_t err)
{
    if (close(fd) != 0 && err == ESP_OK) err = io_error(errno);
    return finish(err);
}

esp_err_t ek_spiffs_read(const char *name, void *data, size_t capacity, size_t *size)
{
    if (!size || (!data && capacity)) return ESP_ERR_INVALID_ARG;
    *size = 0;
    if (atomic_flag_test_and_set(&fs_busy)) return ESP_ERR_INVALID_STATE;
    int fd;
    esp_err_t err = open_file(name, O_RDONLY, &fd);
    if (err != ESP_OK) return finish(err);
    err = file_size(fd, size);
    if (err != ESP_OK || !data) return close_file(fd, err);
    if (*size > capacity) return close_file(fd, ESP_ERR_INVALID_SIZE);

    size_t offset = 0;
    while (offset < *size) {
        ssize_t n = read(fd, (uint8_t *)data + offset, *size - offset);
        if (n <= 0) return close_file(fd, n < 0 ? io_error(errno) : ESP_FAIL);
        offset += (size_t)n;
    }
    return close_file(fd, ESP_OK);
}

esp_err_t ek_spiffs_write(const char *name, const void *data, size_t size,
                          size_t max_file_size, ek_spiffs_mode_t mode)
{
    if ((!data && size) || !max_file_size || max_file_size > INT32_MAX) return ESP_ERR_INVALID_ARG;
    if (size > max_file_size) return ESP_ERR_INVALID_SIZE;
    int flags = O_WRONLY | O_CREAT;
    switch (mode) {
        case EK_SPIFFS_CREATE_NEW: flags |= O_EXCL; break;
        case EK_SPIFFS_APPEND: flags |= O_APPEND; break;
        case EK_SPIFFS_REPLACE: flags |= O_TRUNC; break;
        default: return ESP_ERR_INVALID_ARG;
    }
    if (atomic_flag_test_and_set(&fs_busy)) return ESP_ERR_INVALID_STATE;
    int fd;
    esp_err_t err = open_file(name, flags, &fd);
    if (err != ESP_OK) return finish(err);
    if (mode == EK_SPIFFS_APPEND) {
        size_t previous;
        err = file_size(fd, &previous);
        if (err != ESP_OK) return close_file(fd, err);
        if (previous > max_file_size - size) return close_file(fd, ESP_ERR_INVALID_SIZE);
    }
    size_t offset = 0;
    while (offset < size) {
        ssize_t n = write(fd, (const uint8_t *)data + offset, size - offset);
        if (n <= 0) return close_file(fd, n < 0 ? io_error(errno) : ESP_FAIL);
        offset += (size_t)n;
    }
    if (fsync(fd) < 0) err = io_error(errno);
    return close_file(fd, err);
}
