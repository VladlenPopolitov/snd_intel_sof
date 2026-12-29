make clean && make
sudo kldunload snd_intel_sof
sudo kldload ./snd_intel_sof.ko
dmesg | tail -n 15
cat /dev/sndstat
