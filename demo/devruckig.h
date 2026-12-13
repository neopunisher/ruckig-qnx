/*
 * devruckig.h - a tiny QNX resource manager that exposes a text device
 * (default /dev/ruckig): read() returns a snapshot from `fmt`, write() hands
 * each written line to `cmd`. It runs in its own thread; client priority is
 * inherited through QNX message passing, so a prio-10 `cat` never runs at the
 * control loop's priority.
 * Copyright (c) 2026 Carter Cole. MIT License.
 */
#ifndef DEVRUCKIG_H
#define DEVRUCKIG_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef int (*devruckig_format_fn)(char *buf, size_t len, void *user);   /* returns length */
typedef int (*devruckig_command_fn)(const char *line, void *user);       /* returns EOK or errno */
int devruckig_start(const char *path, devruckig_format_fn fmt, devruckig_command_fn cmd, void *user);
#ifdef __cplusplus
}
#endif
#endif
