# Makefile for xDrive Control for BMW EntryNav2 (G-Series)
# Target Architecture: armhf (TI DRA72x Cortex-A15, Alpine Linux)

VERSION ?= 0.1.0
BUILD_DIR ?= build
DIST_DIR ?= dist

CXX ?= g++
CXXFLAGS ?= -O2 -Wall -Wextra -std=c++14 -pthread
ARM_CXX ?= arm-linux-gnueabihf-g++
ARM_CXXFLAGS ?= -O2 -Wall -Wextra -std=c++14 -march=armv7-a -mfpu=vfpv3-d16 -mfloat-abi=hard -pthread

DAEMON_SRCS = daemon/main.cpp daemon/uds_transport.cpp daemon/vtg_client.cpp
PLUGIN_SRCS = plugin/src/libXDriveG.cpp

.PHONY: all host-cli assets package clean check

all: host-cli assets

# Host build for PC testing / simulation
host-cli: $(BUILD_DIR)/xdrive_cli

$(BUILD_DIR)/xdrive_cli: $(DAEMON_SRCS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -I daemon $^ -o $@

# ARM build (when cross compiler is available or inside Docker)
arm: $(BUILD_DIR)/arm/xdrive_cli $(BUILD_DIR)/arm/libXDriveG.so

$(BUILD_DIR)/arm/xdrive_cli: $(DAEMON_SRCS)
	@mkdir -p $(BUILD_DIR)/arm
	$(ARM_CXX) $(ARM_CXXFLAGS) -I daemon $^ -o $@

$(BUILD_DIR)/arm/libXDriveG.so: $(PLUGIN_SRCS)
	@mkdir -p $(BUILD_DIR)/arm
	$(ARM_CXX) $(ARM_CXXFLAGS) -fPIC -shared $^ -o $@

# Assets generation (Text and Image zips for HMI)
assets:
	python plugin/build_plugin_assets.py

# Package release tar archive
package: assets
	python tools/package_release.py --version $(VERSION)

# Run test suite
check:
	python -m unittest discover -s tests -p "test_*.py"

clean:
	rm -rf $(BUILD_DIR) $(DIST_DIR)
	rm -f plugin/XDriveG_ALL_Texts.zip plugin/XDriveG_ALL_Images.zip
