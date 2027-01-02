#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int remote_log_output_printf(const uint8_t *log, uint32_t len);

#if defined(CONFIG_REMOTE_LOG_RING_BUFFER) && CONFIG_REMOTE_LOG_RING_BUFFER
void remote_logger_init(void);
size_t remote_logger_copy_ring(char *dst, size_t dst_size, uint32_t *total_bytes_out);
void remote_logger_clear_ring(void);
#endif

#ifdef __cplusplus
}
#endif
