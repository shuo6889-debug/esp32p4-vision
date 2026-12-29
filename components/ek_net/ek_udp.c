#include "ek_udp.h"
#include <errno.h>
#include <limits.h>
#include <string.h>
#include "lwip/inet.h"
#include "lwip/sockets.h"

static esp_err_t socket_error(int code)
{
    if (code == EAGAIN || code == EWOULDBLOCK || code == ETIMEDOUT) return ESP_ERR_TIMEOUT;
    if (code == ENOMEM || code == ENOBUFS) return ESP_ERR_NO_MEM;
    if (code == EMSGSIZE) return ESP_ERR_INVALID_SIZE;
    return ESP_FAIL;
}

esp_err_t ek_udp_open(uint16_t local_port, uint32_t timeout_ms, int *out_fd)
{
    if (!out_fd || *out_fd != -1 || !timeout_ms || timeout_ms > INT32_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return socket_error(errno);
    struct timeval tv = {
        .tv_sec = timeout_ms / 1000,
        .tv_usec = (timeout_ms % 1000) * 1000,
    };
    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(local_port),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0 ||
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) < 0 ||
        bind(fd, (const struct sockaddr *)&addr, sizeof(addr)) < 0) {
        esp_err_t result = socket_error(errno);
        close(fd);
        return result;
    }
    *out_fd = fd;
    return ESP_OK;
}

esp_err_t ek_udp_send(int fd, const ek_udp_peer_t *peer, const void *data, size_t size)
{
    if (fd < 0 || !peer || !peer->port || !data || !size ||
        !memchr(peer->ip, '\0', sizeof(peer->ip))) return ESP_ERR_INVALID_ARG;
    if (size > 65507) return ESP_ERR_INVALID_SIZE;
    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(peer->port),
    };
    if (inet_pton(AF_INET, peer->ip, &addr.sin_addr) != 1) return ESP_ERR_INVALID_ARG;
    ssize_t n = sendto(fd, data, size, 0, (const struct sockaddr *)&addr, sizeof(addr));
    if (n < 0) return socket_error(errno);
    return (size_t)n == size ? ESP_OK : ESP_FAIL;
}

esp_err_t ek_udp_recv(int fd, void *data, size_t capacity, size_t *size, ek_udp_peer_t *from)
{
    if (!size) return ESP_ERR_INVALID_ARG;
    *size = 0;
    if (fd < 0 || !data || !capacity || capacity > INT_MAX) return ESP_ERR_INVALID_ARG;
    struct sockaddr_in addr = {0};
    struct iovec iov = { .iov_base = data, .iov_len = capacity };
    struct msghdr msg = {
        .msg_name = &addr,
        .msg_namelen = sizeof(addr),
        .msg_iov = &iov,
        .msg_iovlen = 1,
    };
    // recvmsg 能报告 MSG_TRUNC，防止将被截断的协议帧当作完整帧处理。
    ssize_t n = recvmsg(fd, &msg, 0);
    if (n < 0) return socket_error(errno);
    if ((msg.msg_flags & MSG_TRUNC) || (size_t)n > capacity) return ESP_ERR_INVALID_SIZE;
    if (from) {
        if (!inet_ntop(AF_INET, &addr.sin_addr, from->ip, sizeof(from->ip))) return ESP_FAIL;
        from->port = ntohs(addr.sin_port);
    }
    *size = (size_t)n;
    return ESP_OK;
}

esp_err_t ek_udp_close(int *fd)
{
    if (!fd || *fd < -1) return ESP_ERR_INVALID_ARG;
    if (*fd == -1) return ESP_OK;
    if (close(*fd) < 0) return socket_error(errno);
    *fd = -1;
    return ESP_OK;
}
