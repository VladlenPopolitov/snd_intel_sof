# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Vladlen Popolitov


KMOD=	snd_intel_sof
SRCS=	sof_pci.c sof_dsp.c sof_ipc.c sof_pcm.c sof_hda_codec.c
SRCS+=	device_if.h bus_if.h pci_if.h channel_if.h mixer_if.h
SRCS+=	vnode_if.h opt_acpi.h
CFLAGS+= -I${.CURDIR}/vendor -DCONFIG_IPC_MAJOR_3=1 -DCONFIG_IPC_MAJOR_4=0


.include <bsd.kmod.mk>

test: .PHONY
	python3 ${.CURDIR}/tests/run_tests.py --mode smoke

test-stress: .PHONY
	python3 ${.CURDIR}/tests/run_tests.py --mode stress --with-devctl-suspend
