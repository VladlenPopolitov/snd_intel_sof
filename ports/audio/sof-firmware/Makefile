PORTNAME=	sof-firmware
DISTVERSIONPREFIX=	v
DISTVERSION=	2026.09.2
CATEGORIES=	audio

MAINTAINER=	vladlen@FreeBSD.org
COMMENT=	Intel Sound Open Firmware binaries and topology files
WWW=	https://github.com/thesofproject/sof-bin

LICENSE=	INTEL
LICENSE_NAME=	Intel Firmware Redistribution License
LICENSE_FILE=	${WRKSRC}/LICENCE.Intel
LICENSE_PERMS=	dist-mirror dist-sell pkg-mirror pkg-sell auto-accept

USE_GITHUB=	yes
GH_ACCOUNT=	thesofproject
GH_PROJECT=	sof-bin

NO_BUILD=	yes
NO_ARCH=	yes

do-install:
	${MKDIR} ${STAGEDIR}/boot/firmware/ipc3 ${STAGEDIR}/boot/firmware/ipc4
	${INSTALL_DATA} ${WRKSRC}/v2.2.x/sof-v2.2/intel-signed/sof-cml.ri \
		${WRKSRC}/v2.2.x/sof-v2.2/intel-signed/sof-icl.ri \
		${WRKSRC}/v2.2.x/sof-v2.2/intel-signed/sof-jsl.ri \
		${WRKSRC}/v2.2.x/sof-v2.2/intel-signed/sof-tgl.ri \
		${WRKSRC}/v2.2.x/sof-v2.2/intel-signed/sof-adl.ri \
		${WRKSRC}/v2.2.x/sof-v2.2/intel-signed/sof-rpl.ri \
		${STAGEDIR}/boot/firmware/ipc3
	${INSTALL_DATA} ${WRKSRC}/v2.2.x/sof-tplg-v2.2.1/sof-hda-generic-1ch.tplg \
		${WRKSRC}/v2.2.x/sof-tplg-v2.2.1/sof-hda-generic-2ch.tplg \
		${WRKSRC}/v2.2.x/sof-tplg-v2.2.1/sof-hda-generic-4ch.tplg \
		${STAGEDIR}/boot/firmware/ipc3
	${INSTALL_DATA} ${WRKSRC}/v2.12.x/sof-ipc4-v2.12/tgl/intel-signed/sof-tgl.ri \
		${WRKSRC}/v2.12.x/sof-ipc4-v2.12/adl/intel-signed/sof-adl.ri \
		${WRKSRC}/v2.12.x/sof-ipc4-v2.12/rpl/intel-signed/sof-rpl.ri \
		${STAGEDIR}/boot/firmware/ipc4
	${INSTALL_DATA} ${WRKSRC}/v2.12.x/sof-ipc4-tplg-v2.12/sof-hda-generic-2ch.tplg \
		${WRKSRC}/v2.12.x/sof-ipc4-tplg-v2.12/sof-hda-generic-4ch.tplg \
		${STAGEDIR}/boot/firmware/ipc4
	${INSTALL_DATA} ${WRKSRC}/v2.15.x/sof-ipc4-v2.15/mtl/intel-signed/sof-mtl.ri \
		${STAGEDIR}/boot/firmware/ipc4
	${INSTALL_DATA} ${WRKSRC}/v2.15.x/sof-ipc4-v2.15/arl-s/intel-signed/sof-arl-s.ri \
		${STAGEDIR}/boot/firmware/ipc4/sof-arl.ri
	${INSTALL_DATA} ${WRKSRC}/v2.15.x/sof-ipc4-v2.15/lnl/intel-signed/sof-lnl.ri \
		${STAGEDIR}/boot/firmware/ipc4
	${INSTALL_DATA} ${WRKSRC}/v2.15.x/sof-ipc4-v2.15/ptl/intel-signed/sof-ptl.ri \
		${WRKSRC}/v2.15.x/sof-ipc4-v2.15/ptl/intel-signed/sof-ptl-openmodules.ri \
		${STAGEDIR}/boot/firmware/ipc4
	${INSTALL_DATA} ${WRKSRC}/v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-ace1-1ch.tplg \
		${WRKSRC}/v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-ace1-2ch-dax.tplg \
		${WRKSRC}/v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-ace1-2ch.tplg \
		${WRKSRC}/v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-ace1-4ch.tplg \
		${WRKSRC}/v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-ace1-idisp-2ch.tplg \
		${WRKSRC}/v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-ace1-idisp-4ch.tplg \
		${WRKSRC}/v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-ace3-1ch.tplg \
		${WRKSRC}/v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-ace3-2ch-dax.tplg \
		${WRKSRC}/v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-ace3-2ch.tplg \
		${WRKSRC}/v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-ace3-4ch.tplg \
		${WRKSRC}/v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-ace3-idisp-2ch.tplg \
		${WRKSRC}/v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-ace3-idisp-4ch.tplg \
		${STAGEDIR}/boot/firmware/ipc4

.include <bsd.port.mk>
