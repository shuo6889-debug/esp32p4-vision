/**
 * @file ek_udp.h
 * @brief IPv4 UDP 单播，按数据报收发二进制内容。
 *
 * 在初始化网络栈并取得 IP 后调用。同一描述符由一个任务管理，其他任务需通过
 * 队列或互斥锁串行访问。不要在另一个任务阻塞接收期间关闭或复用描述符。
 *
 * @code
 * #include "ek_udp.h"
 * #include "esp_log.h"
 *
 * void demo_udp(void)
 * {
 *     // 在同一局域网的电脑运行 UDP 回显程序，将 IP 和端口改为电脑实际值。
 *     ek_udp_peer_t server = { .ip = "192.168.1.10", .port = 9000 };
 *     int fd = -1;
 *     esp_err_t err = ek_udp_open(0, 2000, &fd);
 *     if (err != ESP_OK) {
 *         ESP_LOGE("udp_demo", "打开失败 %s", esp_err_to_name(err));
 *         return;
 *     }
 *     const char ping[] = "ping";
 *     err = ek_udp_send(fd, &server, ping, sizeof(ping) - 1);
 *     if (err == ESP_OK) {
 *         uint8_t bytes[256];
 *         size_t size;
 *         ek_udp_peer_t from;
 *         err = ek_udp_recv(fd, bytes, sizeof(bytes), &size, &from);
 *         if (err == ESP_OK) {
 *             ESP_LOGI("udp_demo", "来自 %s:%u，共 %zu 字节", from.ip, (unsigned)from.port, size);
 *             // 只处理 bytes[0..size-1]，并按业务要求检查来源和内容。
 *         }
 *     }
 *     if (err != ESP_OK) ESP_LOGW("udp_demo", "收发失败 %s", esp_err_to_name(err));
 *     err = ek_udp_close(&fd);
 *     if (err != ESP_OK) ESP_LOGE("udp_demo", "关闭失败 %s", esp_err_to_name(err));
 * }
 * @endcode
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** IPv4 端点。发送时可直接传入，接收时可取得发件人地址并用来回复。 */
typedef struct {
    char ip[16];     /**< 点分十进制字符串，含 NUL，例如 "192.168.1.2"。 */
    uint16_t port;   /**< 主机字节序端口号，发送时必须非零。 */
} ek_udp_peer_t;

/**
 * @brief 绑定所有 IPv4 网卡。服务器传入固定端口，客户端可选 0 让系统分配。
 * @param timeout_ms 收发超时，范围 1～INT32_MAX 毫秒。
 * @param[out] out_fd 请传入初始值为 -1 的描述符地址。成功后由调用方负责关闭。
 */
esp_err_t ek_udp_open(uint16_t local_port, uint32_t timeout_ms, int *out_fd);

/**
 * @brief 发送一个 UDP 数据报。size 为 1～65507 字节，大包受 MTU、分片与内存限制。
 * @return ESP_OK 仅表示协议栈接受数据。UDP 不提供到达或顺序保证。
 */
esp_err_t ek_udp_send(int fd, const ek_udp_peer_t *peer, const void *data, size_t size);

/**
 * @brief 收取一个数据报。不追加 NUL，空数据报也可成功接收。
 * @param[out] size 成功时为收到的字节数，失败时为 0。
 * @param[out] from 可传 NULL。非空时成功后输出来源 IPv4 和端口。
 * @return ESP_ERR_TIMEOUT 表示本次等待超时。数据报过长时丢弃剩余内容，返回
 *         ESP_ERR_INVALID_SIZE，此时不要使用缓冲区中的数据。
 */
esp_err_t ek_udp_recv(int fd, void *data, size_t capacity, size_t *size, ek_udp_peer_t *from);

/** @brief 关闭后将描述符置为 -1，重复关闭 -1 也返回 ESP_OK。 */
esp_err_t ek_udp_close(int *fd);

#ifdef __cplusplus
}
#endif
