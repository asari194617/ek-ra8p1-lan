/* SPDX-License-Identifier: MIT */
/* Used only for the Cortex-M85 compile check. */
#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H
#define configUSE_PREEMPTION 1
#define configUSE_COUNTING_SEMAPHORES 1
#define configMAX_PRIORITIES 5
#define configMINIMAL_STACK_SIZE 256
#define configTICK_RATE_HZ 1000
#define configMAX_TASK_NAME_LEN 16
#define configUSE_16_BIT_TICKS 0
#define configUSE_IDLE_HOOK 0
#define configUSE_TICK_HOOK 0
#define configENABLE_FPU 0
#define configENABLE_MPU 0
#define configENABLE_MVE 0
#define configENABLE_TRUSTZONE 0
#define configRUN_FREERTOS_SECURE_ONLY 1
#define configMAX_SYSCALL_INTERRUPT_PRIORITY 0x80
#define configCPU_CLOCK_HZ 100000000
#define INCLUDE_vTaskDelay 1
#endif
