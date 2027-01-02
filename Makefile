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
MANDIR?= ${PREFIX}/share/man
MAN_LOCALES= en ru_RU.UTF-8

.for _lang in ${MAN_LOCALES}
snd_intel_sof.${_lang}.4.gz: ${.CURDIR}/man/${_lang}/snd_intel_sof.4
	gzip -cn ${.ALLSRC} > ${.TARGET}
CLEANFILES+= snd_intel_sof.${_lang}.4.gz
.endfor

install: all .PHONY
	${INSTALL} -d ${DESTDIR}${KMODDIR} ${DESTDIR}${PREFIX}/etc/rc.d
	${INSTALL} -m 0555 ${KMOD}.ko ${DESTDIR}${KMODDIR}/${KMOD}.ko
	${INSTALL} -m 0555 ${.CURDIR}/rc.d/snd_intel_sof ${DESTDIR}${PREFIX}/etc/rc.d/snd_intel_sof
	${INSTALL} -d ${DESTDIR}${MANDIR}/man4
	${INSTALL} -m 0444 snd_intel_sof.en.4.gz ${DESTDIR}${MANDIR}/man4/snd_intel_sof.4.gz
	${INSTALL} -d ${DESTDIR}${MANDIR}/ru_RU.UTF-8/man4
	${INSTALL} -m 0444 snd_intel_sof.ru_RU.UTF-8.4.gz ${DESTDIR}${MANDIR}/ru_RU.UTF-8/man4/snd_intel_sof.4.gz
.if empty(DESTDIR)
	kldxref ${KMODDIR}
.endif

deinstall: .PHONY
	rm -f ${DESTDIR}${KMODDIR}/${KMOD}.ko \
	    ${DESTDIR}${PREFIX}/etc/rc.d/snd_intel_sof \
	    ${DESTDIR}${MANDIR}/man4/snd_intel_sof.4.gz \
	    ${DESTDIR}${MANDIR}/ru_RU.UTF-8/man4/snd_intel_sof.4.gz
.if empty(DESTDIR)
	kldxref ${KMODDIR}
.endif

.include <bsd.kmod.mk>

all: snd_intel_sof.en.4.gz snd_intel_sof.ru_RU.UTF-8.4.gz
