#include "stdint.h"
#include "stdio.h"
#include "string.h"
#include "stddef.h"

#include "cmd.h"

#include "shell.h"
#include "FreeRTOS.h"
#include "task.h"
#include "lisa_mem.h"
#include "power_manager.h"
#if defined(CONFIG_CHERRYUSB) && CONFIG_CHERRYUSB
#include "app_usb_cherry.h"
#endif
#if defined(CONFIG_REMOTE_LOG_RING_BUFFER) && CONFIG_REMOTE_LOG_RING_BUFFER
#include "remote_logger.h"
#endif

#define RECOVERY_REBOOT_TASK_STACK_SIZE 1024U
#define RECOVERY_REBOOT_DELAY_MS        20U

static int reboot_cmd_handler(int argc, char **argv)
{
    power_reboot_soft();

    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, reboot,
                 reboot_cmd_handler, reboot);

static void recovery_reboot_task(void *arg)
{
    (void)arg;

    /* Let the one-shot ADB shell command return before closing its service. */
    vTaskDelay(pdMS_TO_TICKS(RECOVERY_REBOOT_DELAY_MS));

#if defined(CONFIG_CHERRYUSB) && CONFIG_CHERRYUSB
    app_usb_prepare_reboot();
#endif
    power_reboot_recovery();
}

static int recovery_cmd_handler(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    if (xTaskCreate(recovery_reboot_task, "recovery", RECOVERY_REBOOT_TASK_STACK_SIZE, NULL,
                    configMAX_PRIORITIES - 1, NULL) != pdPASS) {
        printf("Failed to schedule recovery reboot\n");
        return -1;
    }

    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, recovery,
                 recovery_cmd_handler, recovery);

static int threads_cmd(int argc, char **argv)
{
    Shell *shell = shellGetCurrent();
    uint32_t tasks = uxTaskGetNumberOfTasks();
    TaskStatus_t *item = lisa_mem_alloc(tasks * sizeof(TaskStatus_t));
    if (item) {
        uint32_t total = 0;
        tasks = uxTaskGetSystemState(item, tasks, &total);
        if (total > 0) {
            shellPrint(shell, "%s", "\n---------------------------------------------------------------------------------------------\n");
            shellPrint(shell, "%s", "Name                      State  Prio  Stack  MinFree    MaxUsed    Tid    Call100US      PCT\n");
            shellPrint(shell, "%s", "---------------------------------------------------------------------------------------------\n");
            for (uint32_t i = 0, pct = 0; i < tasks; i++) {
                uint32_t stack_size = (item[i].pxEndOfStack - item[i].pxStackBase + 2) * sizeof(StackType_t);
                uint32_t min_free = item[i].usStackHighWaterMark * sizeof(StackType_t);
                float max_used_pct = 100.0f - (float)min_free / (float)stack_size * 100.0f;
                
                if ((pct = (uint32_t)(100.0f * item[i].ulRunTimeCounter / total))) {
                    shellPrint(shell, "%-25s %-6c %-6u %-6u %-10u %-10.1f %-6u %-12u %5u%%\n",
                               item[i].pcTaskName, "XRBSD"[item[i].eCurrentState], item[i].uxCurrentPriority,
                               stack_size, min_free, max_used_pct, item[i].xTaskNumber,
                               item[i].ulRunTimeCounter, pct);
                } else {
                    shellPrint(shell, "%-25s %-6c %-6u %-6u %-10u %-10.1f %-6u %-12u %5s%%\n",
                               item[i].pcTaskName, "XRBSD"[item[i].eCurrentState], item[i].uxCurrentPriority,
                               stack_size, min_free, max_used_pct, item[i].xTaskNumber,
                               item[i].ulRunTimeCounter, "<1");
                }
            }
            shellPrint(shell, "%s", "---------------------------------------------------------------------------------------------\n\n");
        }
        lisa_mem_free(item);
    }

    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, threads,
                 threads_cmd, show threads info);

#if defined(CONFIG_REMOTE_LOG_RING_BUFFER) && CONFIG_REMOTE_LOG_RING_BUFFER
#define APLOG_WRITE_CHUNK_BYTES  256U
#define APLOG_FRAMING_HEADROOM   128U

static int aplog_cmd_handler(int argc, char **argv)
{
    Shell *shell = shellGetCurrent();
    if (shell == NULL || shell->write == NULL) {
        return -1;
    }

    if (argc >= 2) {
        if (argc == 2 && strcmp(argv[1], "clear") == 0) {
            remote_logger_clear_ring();
            shellPrint(shell, "AP log ring cleared\n");
            return 0;
        }
        shellPrint(shell, "Usage: aplog [clear]\n");
        return -1;
    }

    size_t snap_cap = (size_t)CONFIG_REMOTE_LOG_RING_BUFFER_SIZE;
#if defined(CONFIG_ADB_SHELL_BUFFER_SIZE) && (CONFIG_ADB_SHELL_BUFFER_SIZE > APLOG_FRAMING_HEADROOM)
    const size_t adb_max_body = (size_t)(CONFIG_ADB_SHELL_BUFFER_SIZE - APLOG_FRAMING_HEADROOM);
    if (snap_cap > adb_max_body) {
        snap_cap = adb_max_body;
    }
#endif

    char *snap = lisa_mem_alloc((uint32_t)snap_cap);
    if (snap == NULL) {
        shellPrint(shell, "Failed to allocate AP log snapshot buffer\n");
        return -1;
    }

    uint32_t total = 0U;
    size_t count = remote_logger_copy_ring(snap, snap_cap, &total);
    shellPrint(shell, "=== AP Log Ring (showing %u / total %u bytes) ===\n",
               (unsigned)count, (unsigned)total);

    for (size_t i = 0U; i < count; i++) {
        if (snap[i] == '\0') {
            snap[i] = ' ';
        }
    }
    size_t offset = 0U;
    while (offset < count) {
        size_t chunk = count - offset;
        if (chunk > APLOG_WRITE_CHUNK_BYTES) {
            chunk = APLOG_WRITE_CHUNK_BYTES;
        }
        shell->write(snap + offset, (unsigned short)chunk);
        offset += chunk;
    }

    shellPrint(shell, "\n=== END AP Log ===\n");
    lisa_mem_free(snap);
    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN, aplog,
                 aplog_cmd_handler, show captured AP logs);
#endif
