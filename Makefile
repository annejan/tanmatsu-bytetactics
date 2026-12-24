# SPDX-FileCopyrightText: 2024 Nicolai Electronics
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: CC0-1.0
#
# tanmatsu-ta: the Makefile of tanmatsu-dethrace, for the Tanmatsu only, with
# the badge targets from port-kit.mk.
# There are no flash, flashmonitor, erase or monitor targets of its own: a
# Tanmatsu app goes on the badge over badgelink, never over a serial port.

# Device parameters
DEVICE ?= tanmatsu

# Application metadata
APP_SLUG ?= com.annejan.totala
APP_TITLE ?= Total Annihilation
APP_REVISION ?= 4
APP_DIR ?= /int/apps/$(APP_SLUG)

# Build parameters
# The game's code is a library of its own, compiled by clang into
# build/ta_game (tools/host/gen_build.py). JOBS: parallel jobs of each build.
JOBS ?= 5
export TA_JOBS := $(JOBS)
# RELEASE=1: no log or console (sdkconfigs/release, which keeps the crash
# record), in a build folder of its own.
RELEASE ?= 0
ifeq ($(RELEASE), 1)
VARIANT := -release
VARIANT_SDKCONFIG := ;sdkconfigs/release
endif
# STUB=1: a stand-in for the game library (port/host_tanmatsu/stub), to check
# the app around the game without it. In a build folder of its own.
STUB ?= 0
ifeq ($(STUB), 1)
VARIANT := $(VARIANT)-stub
endif
# CACHE=512: a 512 KB L2 cache in place of 256 KB, in a build folder of its
# own. An experiment: it leaves little internal RAM (sdkconfigs/cache512).
CACHE ?= 256
ifeq ($(CACHE), 512)
VARIANT := $(VARIANT)-cache512
VARIANT_SDKCONFIG := $(VARIANT_SDKCONFIG);sdkconfigs/cache512
else ifneq ($(CACHE), 256)
$(error "CACHE is 256 (the default) or 512")
endif
IDF_VERSION ?= v6.0.2
BUILD ?= build/$(DEVICE)$(VARIANT)
SDKCONFIG_DEFAULTS ?= sdkconfigs/general;sdkconfigs/$(DEVICE)$(VARIANT_SDKCONFIG)
SDKCONFIG ?= sdkconfig_$(DEVICE)$(VARIANT)

# SDK: a .IDF_PATH file, then ./esp-idf, then an EIM install
IDF_PATH ?= $(shell if [ -f .IDF_PATH ]; then cat .IDF_PATH; elif [ -d "`pwd`/esp-idf" ]; then echo "`pwd`/esp-idf"; else echo '$(HOME)/.espressif/$(IDF_VERSION)/esp-idf'; fi)
IDF_TOOLS_PATH ?= $(shell if [ -f .IDF_TOOLS_PATH ]; then cat .IDF_TOOLS_PATH; elif [ -d "`pwd`/esp-idf-tools" ]; then echo "`pwd`/esp-idf-tools"; else echo '$(HOME)/.espressif/tools'; fi)
IDF_SOURCE ?= $(shell if [ -f .IDF_PATH ] || [ -d "`pwd`/esp-idf" ]; then echo '$(IDF_PATH)/export.sh'; else echo '$(HOME)/.espressif/tools/activate_idf_$(IDF_VERSION).sh'; fi)
IDF_EXPORT_QUIET ?= 1
IDF_GITHUB_ASSETS ?= dl.espressif.com/github_assets

MAKEFLAGS += --silent
SHELL := /usr/bin/env bash

ifeq ($(DEVICE), tanmatsu)
IDF_TARGET ?= esp32p4
else
$(error "This port runs on the Tanmatsu only: DEVICE=tanmatsu")
endif

IDF_PARAMS := -B $(BUILD) -DTA_GAME_STUB=$(STUB) -DDEVICE=$(DEVICE) -DSDKCONFIG_DEFAULTS="$(SDKCONFIG_DEFAULTS)" -DSDKCONFIG=$(SDKCONFIG) -DIDF_TARGET=$(IDF_TARGET)

export IDF_PATH
export IDF_TOOLS_PATH
export IDF_GITHUB_ASSETS
export IDF_EXPORT_QUIET

.PHONY: all
all: build

.PHONY: check-sdk
check-sdk:
	@if test -d $(IDF_PATH); then \
		printf '%s\n' "ESP-IDF $(IDF_VERSION) found!"; \
	else \
		printf 'ESP-IDF SDK not found. %s\n' "Install ESP-IDF $(IDF_VERSION) and put its path in .IDF_PATH." >&2; \
		exit 1; \
	fi

.PHONY: build
build: check-sdk
	source "$(IDF_SOURCE)" >/dev/null && \
	if [ ! -f $(BUILD)/build.ninja ] || [ ! -f $(SDKCONFIG) ]; then idf.py $(IDF_PARAMS) reconfigure; fi && \
	ninja -C $(BUILD) -j $(JOBS) all

.PHONY: reconfigure
reconfigure: check-sdk
	source "$(IDF_SOURCE)" >/dev/null && idf.py $(IDF_PARAMS) reconfigure

.PHONY: menuconfig
menuconfig:
	source "$(IDF_SOURCE)" && idf.py $(IDF_PARAMS) menuconfig

.PHONY: size
size:
	source "$(IDF_SOURCE)" >/dev/null && ninja -C $(BUILD) -j $(JOBS) size

# An existing sdkconfig_<device> wins over the fragments: delete it with the
# build folder. The first build configures (idf.py); later ones call ninja,
# which configures again by itself when a CMake file or sdkconfig changed.
.PHONY: clean
clean:
	rm -rf $(BUILD)
	rm -f sdkconfig_*

.PHONY: fullclean
fullclean: clean
	rm -rf build managed_components

APP_EXECUTABLE ?= totala.bin

include port-kit/port-kit.mk
