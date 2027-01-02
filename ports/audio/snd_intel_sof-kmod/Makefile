PORTNAME=	snd_intel_sof
DISTVERSIONPREFIX=	v
DISTVERSION=	0.2.1
CATEGORIES=	audio kld
PKGNAMESUFFIX=	-kmod

MAINTAINER=	vladlen@FreeBSD.org
COMMENT=	Intel Sound Open Firmware (SOF) IPC3/IPC4 audio driver
WWW=	https://github.com/VladlenPopolitov/snd_intel_sof

LICENSE=	BSD2CLAUSE
LICENSE_FILE=	${WRKSRC}/LICENSE

ONLY_FOR_ARCHS=	amd64
ONLY_FOR_ARCHS_REASON=	Intel SOF DSP hardware is only present on x86_64 Intel platforms

USES=	kmod uidfix
USE_GITHUB=	yes
GH_ACCOUNT=	VladlenPopolitov
GH_PROJECT=	snd_intel_sof

OPTIONS_DEFINE=	FIRMWARE
OPTIONS_DEFAULT=	FIRMWARE
FIRMWARE_DESC=	Install Intel SOF firmware and topology files
FIRMWARE_RUN_DEPENDS=	sof-firmware>0:audio/sof-firmware

MAKE_ARGS+=	PREFIX=${PREFIX} KMODDIR=${KMODDIR} MANDIR=${PREFIX}/share/man

.include <bsd.port.mk>
