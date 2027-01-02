#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "remote_logger.h"

#if defined(CONFIG_REMOTE_LOG_RING_BUFFER) && CONFIG_REMOTE_LOG_RING_BUFFER
#include "FreeRTOS.h"
#include "task.h"
#include "lisa_mem.h"
#endif

#define TAG "remote_logger"
#include "lisa_log.h"

#define AP_LOG_BG_COLOR "\033[48;5;239m"  // 深灰色背景（保持原设计）
#define AP_LOG_COLOR_END "\033[0m"  /* 重置颜色 */

#if defined(CONFIG_REMOTE_LOG_RING_BUFFER) && CONFIG_REMOTE_LOG_RING_BUFFER
static char *g_ap_log_buf = NULL;
static uint32_t g_ap_log_head = 0U;
static uint32_t g_ap_log_used = 0U;
static uint32_t g_ap_log_total = 0U;

void remote_logger_init(void)
{
    bool already_init = false;
    taskENTER_CRITICAL();
    already_init = (g_ap_log_buf != NULL);
    taskEXIT_CRITICAL();
    if (already_init) {
        return;
    }

    char *buf = lisa_mem_alloc((uint32_t)CONFIG_REMOTE_LOG_RING_BUFFER_SIZE);
    if (buf == NULL) {
        LOGW("Failed to allocate %u-byte AP log ring buffer",
             (unsigned)CONFIG_REMOTE_LOG_RING_BUFFER_SIZE);
        return;
    }

    taskENTER_CRITICAL();
    if (g_ap_log_buf == NULL) {
        g_ap_log_buf = buf;
        g_ap_log_head = 0U;
        g_ap_log_used = 0U;
        g_ap_log_total = 0U;
        buf = NULL;
    }
    taskEXIT_CRITICAL();

    if (buf != NULL) {
        lisa_mem_free(buf);
    }
}

static void remote_logger_ring_append(const uint8_t *log, uint32_t len)
{
    const uint32_t cap = (uint32_t)CONFIG_REMOTE_LOG_RING_BUFFER_SIZE;

    taskENTER_CRITICAL();
    if (g_ap_log_buf != NULL && cap > 0U) {
        g_ap_log_total += len;
        if (len >= cap) {
            memcpy(g_ap_log_buf, log + (len - cap), cap);
            g_ap_log_head = 0U;
            g_ap_log_used = cap;
        } else {
            uint32_t first = cap - g_ap_log_head;
            if (first > len) {
                first = len;
            }
            memcpy(g_ap_log_buf + g_ap_log_head, log, first);
            if (len > first) {
                memcpy(g_ap_log_buf, log + first, len - first);
            }
            g_ap_log_head = (g_ap_log_head + len) % cap;
            uint32_t next_used = g_ap_log_used + len;
            g_ap_log_used = (next_used > cap) ? cap : next_used;
        }
    }
    taskEXIT_CRITICAL();
}

size_t remote_logger_copy_ring(char *dst, size_t dst_size, uint32_t *total_bytes_out)
{
    const uint32_t cap = (uint32_t)CONFIG_REMOTE_LOG_RING_BUFFER_SIZE;
    uint32_t to_copy = 0U;
    uint32_t total = 0U;

    taskENTER_CRITICAL();
    total = g_ap_log_total;
    if (g_ap_log_buf != NULL && cap > 0U && g_ap_log_used > 0U && dst != NULL && dst_size > 0U) {
        to_copy = (g_ap_log_used > dst_size) ? (uint32_t)dst_size : g_ap_log_used;
        uint32_t start = (g_ap_log_head + cap - to_copy) % cap;
        uint32_t first = cap - start;
        if (first > to_copy) {
            first = to_copy;
        }
        memcpy(dst, g_ap_log_buf + start, first);
        if (to_copy > first) {
            memcpy(dst + first, g_ap_log_buf, to_copy - first);
        }
    }
    taskEXIT_CRITICAL();

    if (total_bytes_out != NULL) {
        *total_bytes_out = total;
    }
    return (size_t)to_copy;
}

void remote_logger_clear_ring(void)
{
    taskENTER_CRITICAL();
    g_ap_log_head = 0U;
    g_ap_log_used = 0U;
    g_ap_log_total = 0U;
    taskEXIT_CRITICAL();
}
#endif

int remote_log_output_printf(const uint8_t *log, uint32_t len)
{
    if (log == NULL || len == 0U) {
        return 0;
    }

#if defined(CONFIG_REMOTE_LOG_RING_BUFFER) && CONFIG_REMOTE_LOG_RING_BUFFER
    remote_logger_ring_append(log, len);
#endif

    // 查找log中的ANSI颜色代码
    const char *color_start = NULL;
    const char *color_end = NULL;

    // 在log中查找 ESC[ 序列开始
    for (uint32_t i = 0U; i + 1U < len; i++) {
        if (log[i] == '\033' && log[i + 1U] == '[') {
            color_start = (const char *)&log[i];
            // 查找颜色代码结束位置（'m'字符）
            for (uint32_t j = i + 2U; j < len; j++) {
                if (log[j] == 'm') {
                    color_end = (const char *)&log[j + 1U];
                    break;
                }
            }
            break;
        }
    }

    int print_len = (len > (uint32_t)INT_MAX) ? INT_MAX : (int)len;

    // 如果找到了颜色代码，组合背景色和log的前景色
    if (color_start && color_end) {
        int color_len = (int)(color_end - color_start);
        LISA_LOG_RAW(AP_LOG_BG_COLOR "%.*s[ap]%.*s" AP_LOG_COLOR_END,
                     color_len, color_start,  // 应用log的颜色（前景色）
                     print_len, (const char *)log);
    } else {
        // 没有找到颜色代码，使用背景色
        LISA_LOG_RAW(AP_LOG_BG_COLOR "[ap]" "%.*s" AP_LOG_COLOR_END,
                     print_len, (const char *)log);
    }

    return 0;
}