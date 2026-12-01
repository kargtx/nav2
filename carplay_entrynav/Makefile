# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# CarPlay-EntryNav: Wired Apple CarPlay for BMW EntryNav2 (DRA72x ARMv7 hard-float, glibc 2.15).

CC        = arm-linux-gnueabihf-gcc
CXX       = arm-linux-gnueabihf-g++
SYSROOT  ?= /sysroot
ARCH      = -march=armv7-a -mfpu=neon -mfloat-abi=hard
CFLAGS   ?= -std=gnu99 -O2 -fPIC $(ARCH)
CXXFLAGS ?= -std=gnu++0x -O2 -Wall -Wextra -fPIC -D_GLIBCXX_USE_CXX11_ABI=0 $(ARCH)
CPPFLAGS += -Iplatform -Icore
HDR_ROOT ?= /opt/hdr-armhf/usr
CPPFLAGS += -I$(HDR_ROOT)/include -I$(HDR_ROOT)/include/arm-linux-gnueabihf
CPPFLAGS += -I$(HDR_ROOT)/include/dbus-1.0 -I$(HDR_ROOT)/lib/arm-linux-gnueabihf/dbus-1.0/include

NBT_INC  = -Inbt_carplay -Inbt_carplay/lwip_port -Ithird_party/lwip/src/include \
           -Ithird_party/monocypher/src -Ithird_party/monocypher/src/optional \
           -Ithird_party/mbedtls-3.6.7/include
MBEDTLS_LIBS = third_party/mbedtls-3.6.7/library/libmbedtls.a \
               third_party/mbedtls-3.6.7/library/libmbedx509.a \
               third_party/mbedtls-3.6.7/library/libmbedcrypto.a

LIBDIRS   = -L$(SYSROOT)/usr/lib -L$(SYSROOT)/lib -L$(SYSROOT)/usr/local/lib
RPATHLINK = -Wl,-rpath-link,$(SYSROOT)/usr/lib:$(SYSROOT)/lib:$(SYSROOT)/usr/local/lib
LDSHLIB   = -Wl,--allow-shlib-undefined $(LIBDIRS) $(RPATHLINK)
COMPAT_LDFLAGS = -static-libstdc++ -static-libgcc -Wl,--wrap=stat -Wl,--wrap=stat64 -Wl,--wrap=fstat -Wl,--wrap=fstat64 -Wl,--wrap=lstat -Wl,--wrap=fcntl -Wl,--wrap=clock_gettime -Wl,--wrap=explicit_bzero
VIDEO_LIBS = -l:libxsvideo.so.4 -l:libdrm_omap.so.1 -l:libdrm.so.2 -lpthread -lrt

CORE_SRC = core/cp_plist.cpp core/cp_crypto.cpp core/cp_ncm.cpp core/cp_mdns.cpp core/mfi_auth.cpp \
           core/iap2_link.cpp core/iap2_messages.cpp core/carplay_hid.cpp core/carplay_video_stream.cpp \
           core/carplay_audio_stream.cpp core/carplay_rtsp.cpp core/carplay_session.cpp

PLATFORM_SRC = platform/omap_dmabuf.cpp platform/evo_ilm.cpp platform/evo_video.cpp platform/evo_process.cpp \
               platform/evo_touch.cpp platform/evo_knob.cpp platform/vmost_client.cpp platform/evo_control.cpp \
               platform/evo_alsa_out.cpp platform/evo_audio.cpp platform/evo_mic.cpp platform/audio_route.cpp \
               platform/evo_pill.cpp platform/peek_timing.cpp platform/usb_carplay.cpp platform/usb_ncm_tap.cpp \
               platform/usb_gadget_carplay.cpp platform/cp_mdns.cpp platform/evo_irq_guard.cpp \
               platform/service_app.cpp platform/main.cpp

LWIP_DIR = third_party/lwip/src
LWIP_SRC = $(LWIP_DIR)/core/init.c $(LWIP_DIR)/core/def.c $(LWIP_DIR)/core/inet_chksum.c $(LWIP_DIR)/core/ip.c \
           $(LWIP_DIR)/core/mem.c $(LWIP_DIR)/core/memp.c $(LWIP_DIR)/core/netif.c $(LWIP_DIR)/core/pbuf.c \
           $(LWIP_DIR)/core/sys.c $(LWIP_DIR)/core/tcp.c $(LWIP_DIR)/core/tcp_in.c $(LWIP_DIR)/core/tcp_out.c \
           $(LWIP_DIR)/core/timeouts.c $(LWIP_DIR)/core/udp.c $(LWIP_DIR)/core/ipv6/ethip6.c \
           $(LWIP_DIR)/core/ipv6/icmp6.c $(LWIP_DIR)/core/ipv6/inet6.c $(LWIP_DIR)/core/ipv6/ip6.c \
           $(LWIP_DIR)/core/ipv6/ip6_addr.c $(LWIP_DIR)/core/ipv6/ip6_frag.c $(LWIP_DIR)/core/ipv6/mld6.c \
           $(LWIP_DIR)/core/ipv6/nd6.c $(LWIP_DIR)/api/api_lib.c $(LWIP_DIR)/api/api_msg.c $(LWIP_DIR)/api/err.c \
           $(LWIP_DIR)/api/netbuf.c $(LWIP_DIR)/api/sockets.c $(LWIP_DIR)/api/tcpip.c $(LWIP_DIR)/netif/ethernet.c
MONO_SRC = third_party/monocypher/src/monocypher.c third_party/monocypher/src/optional/monocypher-ed25519.c
NBT_CSRC = nbt_carplay/cp_util.c nbt_carplay/cp_usb_linux.c nbt_carplay/cp_lockdown.c nbt_carplay/cp_iap2.c \
           nbt_carplay/cp_ncm.c nbt_carplay/cp_net_lwip.c nbt_carplay/cp_bplist.c nbt_carplay/cp_crypto.c \
           nbt_carplay/cp_airplay.c nbt_carplay/lwip_port/sys_arch.c
NBT_CXXSRC = nbt_carplay/cp_acp_linux.cpp nbt_carplay/cp_entrynav_io.cpp nbt_carplay/nbt_carplay_runner.cpp

DAEMON_OBJ = $(CORE_SRC:.cpp=.o) $(PLATFORM_SRC:.cpp=.o) $(LWIP_SRC:.c=.o) $(MONO_SRC:.c=.o) \
             $(NBT_CSRC:.c=.o) $(NBT_CXXSRC:.cpp=.o) platform/glibc215_compat.o
TRIAL_OBJ  = tools/cp_trial.o core/mfi_auth.o core/cp_crypto.o platform/evo_ilm.o platform/evo_process.o \
             platform/evo_alsa_out.o platform/vmost_client.o platform/evo_irq_guard.o platform/usb_carplay.o \
             platform/glibc215_compat.o
CHECK_OBJ  = tools/cp_check.o core/mfi_auth.o core/cp_crypto.o platform/usb_carplay.o platform/evo_irq_guard.o \
             platform/glibc215_compat.o

HMI_SRC = hmiapp/entry_cp_app.cpp hmiapp/bmw_framework.cpp hmiapp/app_log.cpp hmiapp/app_guards.cpp \
          hmiapp/service_link.cpp hmiapp/car_signals.cpp hmiapp/hold_machine.cpp hmiapp/hmi_thread.cpp \
          hmiapp/car_coding.cpp hmiapp/cluster_player.cpp
HMI_OBJ = $(HMI_SRC:.cpp=.o)
HMI_LIBDIRS = -L$(SYSROOT)/opt/hmi/lib -Wl,-rpath-link,$(SYSROOT)/opt/hmi/lib

.PHONY: all daemon hmiapp dev-tools test-host check assets package clean

all: daemon cp-trial hmiapp

%.o: %.cpp
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -MMD -MP -c $< -o $@

third_party/%.o: third_party/%.c
	$(CC) $(CFLAGS) -w $(NBT_INC) -MMD -MP -c $< -o $@

nbt_carplay/%.o: nbt_carplay/%.c
	$(CC) $(CFLAGS) -Wall -Wextra $(NBT_INC) -MMD -MP -c $< -o $@

nbt_carplay/%.o: nbt_carplay/%.cpp
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) $(NBT_INC) -MMD -MP -c $< -o $@

daemon: cp-entrynav
cp-entrynav: $(DAEMON_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(MBEDTLS_LIBS) $(COMPAT_LDFLAGS) $(LDSHLIB) $(VIDEO_LIBS) -ldl

cp-trial: $(TRIAL_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(COMPAT_LDFLAGS) $(LDSHLIB) -lpthread -lrt -ldl

hmiapp: hmiapp/libCPEntryNav.so
$(HMI_OBJ): hmiapp/%.o: hmiapp/%.cpp
	$(CXX) $(CXXFLAGS) -fPIC -fvisibility=hidden -fvisibility-inlines-hidden -MMD -MP -c $< -o $@
hmiapp/libCPEntryNav.so: $(HMI_OBJ) platform/evo_irq_guard.o platform/glibc215_compat.o
	$(CXX) $(CXXFLAGS) -fPIC -shared -Wl,-soname,libCPEntryNav.so -Wl,--exclude-libs,ALL $^ -o $@ \
	    $(COMPAT_LDFLAGS) $(LDSHLIB) $(HMI_LIBDIRS) -l:libAppFramework.A.so -l:libCoreFramework.A.so -lpthread -ldl

dev-tools: cp-check
cp-check: $(CHECK_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(COMPAT_LDFLAGS) $(LDSHLIB) -lpthread -lrt -ldl

HOST_CXX ?= g++
HOST_FLAGS = -std=c++11 -O1 -g -Wall -Wextra -Werror -Iplatform -Icore
HOST_TESTS = test_cp_core

test-host: $(HOST_TESTS)
	python -m unittest discover -s tests -p "test_*.py"

test_cp_core:
	$(HOST_CXX) $(HOST_FLAGS) tests/test_cp_core.cpp $(CORE_SRC) -o tests/test_cp_core && ./tests/test_cp_core

test_cp_plist:
	$(HOST_CXX) $(HOST_FLAGS) tests/test_cp_plist.cpp core/cp_plist.cpp -o tests/test_cp_plist && ./tests/test_cp_plist
test_cp_crypto:
	$(HOST_CXX) $(HOST_FLAGS) tests/test_cp_crypto.cpp core/cp_crypto.cpp -o tests/test_cp_crypto && ./tests/test_cp_crypto
test_iap2:
	$(HOST_CXX) $(HOST_FLAGS) tests/test_iap2.cpp core/iap2_link.cpp core/iap2_messages.cpp core/mfi_auth.cpp core/cp_crypto.cpp core/carplay_hid.cpp -o tests/test_iap2 && ./tests/test_iap2
test_cp_rtsp:
	$(HOST_CXX) $(HOST_FLAGS) tests/test_cp_rtsp.cpp core/carplay_rtsp.cpp core/cp_plist.cpp core/cp_crypto.cpp core/mfi_auth.cpp core/carplay_hid.cpp -o tests/test_cp_rtsp && ./tests/test_cp_rtsp
test_cp_streams:
	$(HOST_CXX) $(HOST_FLAGS) tests/test_cp_streams.cpp core/carplay_video_stream.cpp core/carplay_audio_stream.cpp core/carplay_hid.cpp -o tests/test_cp_streams && ./tests/test_cp_streams
test_usb_carplay:
	$(HOST_CXX) $(HOST_FLAGS) tests/test_usb_carplay.cpp platform/usb_carplay.cpp -o tests/test_usb_carplay && ./tests/test_usb_carplay
test_evo_irq_guard:
	$(HOST_CXX) $(HOST_FLAGS) tests/test_evo_irq_guard.cpp platform/evo_irq_guard.cpp -o tests/test_evo_irq_guard && ./tests/test_evo_irq_guard
test_cp_session:
	$(HOST_CXX) $(HOST_FLAGS) tests/test_cp_session.cpp $(CORE_SRC) -o tests/test_cp_session && ./tests/test_cp_session

assets:
	python hmiapp/make_db.py hmiapp

package:
	python tools/package_release.py --assets-only

clean:
	rm -f $(DAEMON_OBJ) $(TRIAL_OBJ) $(CHECK_OBJ) $(HMI_OBJ) cp-entrynav cp-trial cp-check hmiapp/libCPEntryNav.so
	rm -f tests/test_cp_* tests/test_iap2* tests/test_usb_carplay* tests/test_evo_irq_guard*
	rm -rf dist
