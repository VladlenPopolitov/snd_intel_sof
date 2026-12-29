#!/usr/bin/env sh

#fetch -o firmware/sof-tgl.ri \
#  https://githubusercontent.com
#fetch -o firmware/sof-hda-generic-2ch.tplg \
#  https://githubusercontent.com

#fetch -o firmware/sof.tar.gz \
#    https://github.com/thesofproject/sof-bin/releases/download/v2026.09.2/sof-bin-2026.09.2.tar.gz

#gzip -d firmware/sof.tar.gz

cd firmware
#tar xvf sof.tar
cp sof-bin-2026.09.2/sof/intel-signed/sof-tgl.ri .
cp ./sof-bin-2026.09.2/sof-tplg/sof-hda-generic-2ch.tplg .
cd ..
