#!/bin/bash
set -ex
source /opt/devkitpro/switchvars.sh || true
[ -d /work/meson ] || git clone --depth 1 --branch 1.6.1 https://github.com/mesonbuild/meson.git /work/meson
printf '#!/bin/sh\nexec python3 /work/meson/meson.py "$@"\n' > /usr/local/bin/meson; chmod +x /usr/local/bin/meson
mkdir -p /work && cd /work
# FFmpeg 7.1 patched
[ -d ffmpeg-7.1 ] || git clone --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg-7.1
cd ffmpeg-7.1
patch -Np1 -i /deps/ffmpeg-libnx/ffmpeg-7.1.patch
patch -Np1 -i /deps/ffmpeg-libnx/tls.patch
python3 /deps/ffmpeg-libnx/patch_nvtegra_h264_refs.py libavcodec/nvtegra_h264.c
python3 /deps/ffmpeg-libnx/patch_nvtegra_transfer_guard.py libavutil/hwcontext_nvtegra.c
patch -Np1 -i /deps/ffmpeg-libnx/decoder-clock.patch
patch -Np1 -i /deps/ffmpeg-libnx/hls-reading.patch
patch -Np1 -i /deps/ffmpeg-libnx/hls-recording.patch
patch -Np1 -i /deps/ffmpeg-libnx/hls-long.patch
source /opt/devkitpro/switchvars.sh
./configure --prefix=$PORTLIBS_PREFIX --enable-gpl --disable-shared --enable-static \
    --cross-prefix=aarch64-none-elf- --enable-cross-compile \
    --arch=aarch64 --cpu=cortex-a57 --target-os=horizon --enable-pic \
    --extra-cflags='-D__SWITCH__ -D_GNU_SOURCE -O2 -march=armv8-a -mtune=cortex-a57 -mtp=soft -fPIC -ftls-model=local-exec' \
    --extra-cxxflags='-D__SWITCH__ -D_GNU_SOURCE -O2 -march=armv8-a -mtune=cortex-a57 -mtp=soft -fPIC -ftls-model=local-exec' \
    --extra-ldflags="-fPIE -L${PORTLIBS_PREFIX}/lib -L${DEVKITPRO}/libnx/lib" \
    --disable-runtime-cpudetect --disable-programs --disable-debug --disable-doc --disable-autodetect \
    --enable-asm --enable-neon \
    --disable-avdevice --disable-encoders --disable-muxers \
    --enable-swscale --enable-swresample --enable-network  \
    --disable-protocols --enable-protocol=file,http,https,ftp,tcp,udp,rtmp,tls,httpproxy \
    --enable-zlib --enable-bzlib --enable-libass --enable-libfreetype --enable-libfribidi --enable-libdav1d \
    --enable-libnx --enable-nvtegra
make -j$(nproc)
make install
rm -rf $PORTLIBS_PREFIX/share/ffmpeg
# mpv 0.36.0 patched
cd /work
[ -d mpv-0.36.0 ] || (git clone --depth 1 --branch v0.36.0 https://github.com/mpv-player/mpv.git mpv-0.36.0)
cd mpv-0.36.0
patch -Np1 -i /deps/mpv/deko3d.patch
python3 /deps/mpv/patch_mp_image.py video/mp_image.c
patch -Np1 -i /deps/mpv/drop-buffers.patch
patch -Np1 -i /deps/mpv/ao-thread-log.patch
patch -Np1 -i /deps/mpv/lavfi-one-thread.patch
patch -Np1 -i /deps/mpv/skip-nonref.patch
cd /work
rm -f $PORTLIBS_PREFIX/lib/libmpv.a
/opt/devkitpro/meson-cross.sh switch crossfile.txt build mpv-0.36.0 \
    -Dlibmpv=true -Dcplayer=false -Dtests=false -Dlua=disabled -Ddeko3d=disabled \
    -Dplain-gl=enabled -Dsdl2=disabled -Dlibarchive=disabled -Dlibplacebo=disabled
meson compile -C build
meson install -C build
echo DEPS_DONE
