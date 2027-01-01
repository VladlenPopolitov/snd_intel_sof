# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Vladlen Popolitov


KMOD=	snd_intel_sof
SRCS=	sof_pci.c sof_dsp.c sof_ipc.c sof_ipc4.c sof_pcm.c sof_hda_codec.c sof_codec_quirks.c
SRCS+=	device_if.h bus_if.h pci_if.h channel_if.h mixer_if.h
SRCS+=	vnode_if.h opt_acpi.h
CFLAGS+= -I${.CURDIR}/vendor -DCONFIG_IPC_MAJOR_3=1 -DCONFIG_IPC_MAJOR_4=0

PREFIX?= /usr/local
KMODDIR?= /boot/modules

install: ${KMOD}.ko .PHONY
	${INSTALL} -d ${DESTDIR}${KMODDIR} ${DESTDIR}${PREFIX}/etc/rc.d
	${INSTALL} -m 0555 ${KMOD}.ko ${DESTDIR}${KMODDIR}/${KMOD}.ko
	${INSTALL} -m 0555 ${.CURDIR}/rc.d/snd_intel_sof ${DESTDIR}${PREFIX}/etc/rc.d/snd_intel_sof
.if empty(DESTDIR)
	kldxref ${KMODDIR}
.endif

deinstall: .PHONY
	rm -f ${DESTDIR}${KMODDIR}/${KMOD}.ko ${DESTDIR}${PREFIX}/etc/rc.d/snd_intel_sof
.if empty(DESTDIR)
	kldxref ${KMODDIR}
.endif

.include <bsd.kmod.mk>

test: .PHONY
	python3 ${.CURDIR}/tests/run_tests.py --mode smoke

test-stress: .PHONY
	python3 ${.CURDIR}/tests/run_tests.py --mode stress --with-devctl-suspend
