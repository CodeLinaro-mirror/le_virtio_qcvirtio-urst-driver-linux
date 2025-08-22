/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-only with Linux-syscall-note
 */
#ifndef URST_IOCTL_H
#define URST_IOCTL_H

#include <linux/types.h>
#include <linux/ioctl.h>

#define URST_NAME_MAX_SIZE 64

struct urst_info {
	__u32 id;
	char name[URST_NAME_MAX_SIZE];
};

struct urst_reset {
	__u32 id;
#define URST_ACTION_RESET 0x0
#define URST_ACTION_ASSERT 0x1
#define URST_ACTION_DEASSERT 0x2
	__u8 action;
	__u8 reserved[3];
};

#define URSTIO 'R'
#define URST_IOCTL_GET_CONTROLLERS_COUNT _IOR(URSTIO, 0x00, __u32)
#define URST_IOCTL_GET_CONTROLLER_INFO _IOWR(URSTIO, 0x01, struct urst_info)
#define URST_IOCTL_RESET _IOW(URSTIO, 0x02, struct urst_reset)

#endif /* URST_IOCTL_H */
