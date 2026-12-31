# ps5-native-app-boilerplate - Linux/WSL build entry points.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later

SHELL := /bin/bash
.DEFAULT_GOAL := app

-include .env

# tools/install-host-dependencies.sh keeps the pinned Python packages (Meson,
# Mako, ...) in .deps/python; every recipe sees it first on PATH when present.
ifneq ($(wildcard $(CURDIR)/.deps/python/bin/python3),)
export PATH := $(CURDIR)/.deps/python/bin:$(PATH)
endif

PYROWAVE ?= 1
# Native 2x on Vulkan builds. The runtime preference defaults to Off.
POST_DECODE_FRAMEGEN ?= $(PYROWAVE)
LSFG ?= $(POST_DECODE_FRAMEGEN)
EDEN_ARCHIVE ?=
PYROWAVE_PROBE ?= 0
LAN_TELEMETRY ?= 0
STREAM_SELF_TEST_FPS ?= 0
STREAM_SELF_TEST_RESOLUTION ?= 0
STREAM_SELF_TEST_CODEC ?= 1
# Development only: the update offer comes from update-offer.txt in the app's folder.
UPDATE_DEV_OFFER ?= 0
# With it: seconds after which the build accepts the offer by itself (0: the player answers).
UPDATE_AUTO_ACCEPT ?= 0
VIDEO_OUTPUT_SELF_TEST_FPS ?= 0
STOP_ACTIVE_APP_SELF_TEST ?= 0
TEST_LAB ?= 0
# Test Lab builds keep the settings their earlier measurements were made with.
ifeq ($(TEST_LAB),1)
FEC_SIMD ?= 0
OPUS_SIMD ?= 0
FLIP_POLL_US ?= 500
endif
# Release settings, used by every other build. tools/check-release-settings.py holds
# the expected values and fails CI when a build has others: change both together.
FEC_SIMD ?= 1
OPUS_SIMD ?= 1
FLIP_POLL_US ?= 200
PERFORMANCE_DETAIL ?= 1
AUDIO_MAX_BACKLOG_MS ?= 0
PRESENT_OVERLAP ?= 1
# Developer-only PR0 argv receipt; never enabled in ordinary releases.
LAUNCH_PROOF ?= 0
# Waveform policies: 0 baseline, 1 Balanced (production), 2 low latency (experimental).
HAPTICS_PROFILE ?= 1
HAPTICS_PRIME_FRAMES ?=
HAPTICS_MIN_US ?=
HAPTICS_FRAGMENT_US ?=
ifeq ($(TEST_LAB),1)
override PERFORMANCE_DETAIL := 1
override LAN_TELEMETRY := 0
BUILD_LABEL ?= test-lab-development
export BUILD_LABEL
endif
# Slices requested per frame (1-16), adaptive Videodec2 depth (the Classic setting is depth 1).
VIDEO_SLICES_PER_FRAME ?= 8
DECODER_PIPELINE_DEPTH ?= 3
DECODER_CPU_PRIORITY ?= 700
INPUT_POLL_US ?= 2000
# Longest wait for the H.264/HEVC decoder before its queue is discarded for a
# keyframe; 0 never does.
DECODER_MAX_QUEUE_MS ?= 80
# Developer-only: slows the decoder down, 1 in bursts, 2 all the time.
DECODER_STALL_TEST ?= 0
# Opt-in experiment: GPU render timestamps.
GPU_TIMESTAMPS ?= 0
# Recovery from a lost frame, for each codec: 0 keyframe, 1 reference-frame
# invalidation, 2 intra refresh. REFERENCE_FRAME_INVALIDATION=1 sets both to 1.
REFERENCE_FRAME_INVALIDATION ?= 0
LOSS_RECOVERY_H264 ?= $(REFERENCE_FRAME_INVALIDATION)
LOSS_RECOVERY_HEVC ?= $(REFERENCE_FRAME_INVALIDATION)
# Developer-only: loses one received H.264/HEVC frame, or the end of one PyroWave
# frame, in every N; 0 loses none.
LOSS_TEST_FRAMES ?= 0
# Milliseconds the display is left alone after a stream above 60 Hz or in HDR.
HFR_SETTLE_MS ?= 100
APP_DEFINITIONS ?= GL_GLEXT_PROTOTYPES=1
APP_DEFINITIONS += PROSPEROLIGHT_HFR_SETTLE_MS=$(HFR_SETTLE_MS)
APP_DEFINITIONS += PROSPEROLIGHT_PYROWAVE=$(PYROWAVE)
ifeq ($(LSFG),1)
ifneq ($(POST_DECODE_FRAMEGEN),1)
$(error LSFG=1 needs POST_DECODE_FRAMEGEN=1)
endif
APP_DEFINITIONS += PROSPEROLIGHT_LSFG=1
.PHONY: lsfg-source
lsfg-source:
	@python3 tools/pyrowave/prepare-lsfg.py "$(EDEN_ARCHIVE)"
app: lsfg-source
endif
# Include the picker with filters off by default. Explicit profiles are for developer builds.
UPSCALE ?= $(if $(filter 1,$(LSFG)),auto,off)
ifneq ($(UPSCALE),off)
ifneq ($(LSFG),1)
$(error UPSCALE requires LSFG=1)
endif
UPSCALE_ID_auto := 0
UPSCALE_ID_linear := 1
UPSCALE_ID_cas := 2
UPSCALE_ID_fsr := 3
UPSCALE_ID_luma := 4
UPSCALE_ID := $(UPSCALE_ID_$(UPSCALE))
ifeq ($(UPSCALE_ID),)
$(error UPSCALE must be off, auto, linear, cas, fsr or luma)
endif
UPSCALE_SHARPNESS ?= 50
UPSCALE_DEBAND ?= 0
APP_DEFINITIONS += PROSPEROLIGHT_UPSCALE=1 PROSPEROLIGHT_UPSCALE_DEFAULT=$(UPSCALE_ID) \
                   PROSPEROLIGHT_UPSCALE_SHARPNESS=$(UPSCALE_SHARPNESS) \
                   PROSPEROLIGHT_UPSCALE_DEBAND=$(UPSCALE_DEBAND)
.PHONY: upscale-source
upscale-source:
	@python3 tools/deps.py fetch --group upscale
	@python3 tools/pyrowave/prepare-upscale.py
app: upscale-source
endif
ifeq ($(POST_DECODE_FRAMEGEN),1)
ifneq ($(PYROWAVE),1)
$(error POST_DECODE_FRAMEGEN=1 requires the Vulkan stack built by PYROWAVE=1)
endif
APP_DEFINITIONS += PROSPEROLIGHT_POST_DECODE_FRAMEGEN=1
endif
ifneq ($(filter 1,$(PYROWAVE_PROBE) $(POST_DECODE_FRAMEGEN)),)
ifneq ($(PYROWAVE),1)
$(error PYROWAVE_PROBE=1 requires PYROWAVE=1)
endif
APP_DEFINITIONS += PROSPEROLIGHT_PYROWAVE_PROBE=1
endif
APP_DEFINITIONS += PROSPEROLIGHT_LAN_TELEMETRY=$(LAN_TELEMETRY)
APP_DEFINITIONS += PROSPEROLIGHT_STREAM_SELF_TEST_FPS=$(STREAM_SELF_TEST_FPS)
APP_DEFINITIONS += PROSPEROLIGHT_STREAM_SELF_TEST_RESOLUTION=$(STREAM_SELF_TEST_RESOLUTION)
APP_DEFINITIONS += PROSPEROLIGHT_STREAM_SELF_TEST_CODEC=$(STREAM_SELF_TEST_CODEC)
APP_DEFINITIONS += PROSPEROLIGHT_UPDATE_DEV_OFFER=$(UPDATE_DEV_OFFER)
APP_DEFINITIONS += PROSPEROLIGHT_UPDATE_AUTO_ACCEPT=$(UPDATE_AUTO_ACCEPT)
APP_DEFINITIONS += PROSPEROLIGHT_VIDEO_OUTPUT_SELF_TEST_FPS=$(VIDEO_OUTPUT_SELF_TEST_FPS)
APP_DEFINITIONS += PROSPEROLIGHT_STOP_ACTIVE_APP_SELF_TEST=$(STOP_ACTIVE_APP_SELF_TEST)
APP_DEFINITIONS += PROSPEROLIGHT_FEC_SIMD=$(FEC_SIMD)
APP_DEFINITIONS += PROSPEROLIGHT_OPUS_SIMD=$(OPUS_SIMD)
APP_DEFINITIONS += PROSPEROLIGHT_AUDIO_MAX_BACKLOG_MS=$(AUDIO_MAX_BACKLOG_MS)
APP_DEFINITIONS += PROSPEROLIGHT_PRESENT_OVERLAP=$(PRESENT_OVERLAP)
APP_DEFINITIONS += PROSPEROLIGHT_FLIP_POLL_US=$(FLIP_POLL_US)
APP_DEFINITIONS += PROSPEROLIGHT_PERFORMANCE_DETAIL=$(PERFORMANCE_DETAIL)
APP_DEFINITIONS += PROSPEROLIGHT_LAUNCH_PROOF=$(LAUNCH_PROOF)
APP_DEFINITIONS += PROSPEROLIGHT_TEST_LAB=$(TEST_LAB)
APP_DEFINITIONS += PROSPEROLIGHT_HAPTICS_PROFILE=$(HAPTICS_PROFILE)
ifneq ($(HAPTICS_PRIME_FRAMES),)
APP_DEFINITIONS += PROSPEROLIGHT_HAPTICS_PRIME_FRAMES=$(HAPTICS_PRIME_FRAMES)
endif
ifneq ($(HAPTICS_MIN_US),)
APP_DEFINITIONS += PROSPEROLIGHT_HAPTICS_MIN_US=$(HAPTICS_MIN_US)
endif
ifneq ($(HAPTICS_FRAGMENT_US),)
APP_DEFINITIONS += PROSPEROLIGHT_HAPTICS_FRAGMENT_US=$(HAPTICS_FRAGMENT_US)
endif
APP_DEFINITIONS += VIDEO_SLICES_PER_FRAME=$(VIDEO_SLICES_PER_FRAME)
APP_DEFINITIONS += DECODER_PIPELINE_DEPTH=$(DECODER_PIPELINE_DEPTH)
APP_DEFINITIONS += DECODER_CPU_PRIORITY=$(DECODER_CPU_PRIORITY)
APP_DEFINITIONS += INPUT_POLL_US=$(INPUT_POLL_US)
APP_DEFINITIONS += PROSPEROLIGHT_GPU_TIMESTAMPS=$(GPU_TIMESTAMPS)
APP_DEFINITIONS += DECODER_MAX_QUEUE_MS=$(DECODER_MAX_QUEUE_MS)
APP_DEFINITIONS += DECODER_STALL_TEST=$(DECODER_STALL_TEST)
APP_DEFINITIONS += PROSPEROLIGHT_LOSS_RECOVERY_H264=$(LOSS_RECOVERY_H264)
APP_DEFINITIONS += PROSPEROLIGHT_LOSS_RECOVERY_HEVC=$(LOSS_RECOVERY_HEVC)
APP_DEFINITIONS += PROSPEROLIGHT_LOSS_TEST_FRAMES=$(LOSS_TEST_FRAMES)
BOILERPLATE_KITS := third_party/ps5-native-app-boilerplate/examples
APP_INCLUDE_PATHS ?= third_party/ps5-homebrew-ui/src $(BOILERPLATE_KITS)/update-check $(BOILERPLATE_KITS)/self-update .deps/ps5-opengl/current/include include src src/gamestream platform/ps5 third_party/moonlight-common-c/src third_party/moonlight-common-c/enet/include third_party/moonlight-common-c/nanors third_party/moonlight-common-c/nanors/deps third_party/moonlight-common-c/nanors/deps/obl third_party/mbedtls/include third_party/opus/include
APP_STATIC_ARCHIVES ?= .deps/ps5-opengl/libps5opengl-group.a build/stream-deps/libmoonlight-common-c.a build/stream-deps/libopus.a build/stream-deps/libmbedtls.a build/stream-deps/libmbedx509.a build/stream-deps/libmbedcrypto.a
# The launcher draws with ps5-opengl: its AGC import libraries replace the app's own.
APP_IMPORT_STUBS ?= .deps/ps5-opengl/current/lib/libSceAgc.so build/stubs/libSceAgcDriver.so
# Empty selects the ps5-opengl release pinned in deps.json.
PS5_OPENGL_PREFIX ?=
APP_RUNTIME_MODULES ?=
# The update check asks prosperostore.net through libcurl (the boilerplate's update-check kit).
PACBREW_PACKAGES ?= libcurl libpng libturbojpeg libwebp
PACBREW_INCLUDE_PATHS ?=
PACBREW_STATIC_ARCHIVES ?=
PS5_HOST ?=
FTP_PORT ?= 2121
PS5_FTP_USER ?= anonymous
PS5_FTP_PASSWORD ?= codex
DEPLOY_DRY_RUN ?= 0
TITLE_ID ?=
APP_NAME ?=
APP_CATEGORY ?= game
CONTENT_SUFFIX ?=
HOST_CXX ?= clang++
HOST_TEST_CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror \
	-ffunction-sections -fdata-sections
HOST_TEST_LDFLAGS ?= -Wl,--gc-sections
GTEST_ARGS ?=
# 1 sends the C and C++ compiles through ccache: on by default when ccache is
# installed. USE_CCACHE=0 turns it off.
ifeq ($(origin USE_CCACHE),undefined)
USE_CCACHE := $(if $(shell command -v ccache 2>/dev/null),1,0)
endif
HOST_CCACHE := $(if $(filter-out 0,$(USE_CCACHE)),ccache)
export FEC_SIMD OPUS_SIMD PYROWAVE USE_CCACHE
export APP_DEFINITIONS APP_INCLUDE_PATHS APP_STATIC_ARCHIVES APP_IMPORT_STUBS APP_RUNTIME_MODULES
export PS5_OPENGL_PREFIX
export PACBREW_PACKAGES PACBREW_INCLUDE_PATHS PACBREW_STATIC_ARCHIVES
export PS5_HOST FTP_PORT PS5_FTP_USER PS5_FTP_PASSWORD DEPLOY_DRY_RUN
export TITLE_ID APP_NAME APP_CATEGORY CONTENT_SUFFIX

RUNTIME := runtime/libc.prx
RUNTIME_INPUTS := tools/rebuild-libc.sh \
	$(wildcard tooling/native/*.cpp tooling/native/*.hpp) \
	$(wildcard tooling/native/runtime/*.txt)
HOST_UNIT_TEST := build/tests/prosperolight_tests
HOST_RUNTIME_TEST := build/tests/cpp_runtime_tests
HOST_ELEVATION_TEST := build/tests/elevation_client
STREAM_ARCHIVES := build/stream-deps/libmoonlight-common-c.a \
	build/stream-deps/libopus.a build/stream-deps/libmbedtls.a \
	build/stream-deps/libmbedx509.a build/stream-deps/libmbedcrypto.a
STREAM_INPUTS := deps.json $(wildcard patches/moonlight-common-c/*.patch patches/mbedtls/*.patch patches/opus/*.patch) tools/build-stream-deps.sh tools/native-toolchain.sh \
	include/console_name.h include/ipv6_text.h include/mdns_packet.h include/server_endpoint.h $(wildcard src/gamestream/* platform/ps5/*) \
	$(wildcard third_party/moonlight-common-c/src/* third_party/moonlight-common-c/enet/*) \
	$(wildcard third_party/mbedtls/library/* third_party/mbedtls/include/mbedtls/*) \
	$(wildcard third_party/opus/src/* third_party/opus/include/*)

.PHONY: source-deps all app build init doctor test test-deps test-unit test-integration libc deps deps-verify deps-outdated deps-update deps-bundle pacbrew pacbrew-list stream-deps assets-check format format-check tidy lint check deploy undeploy clean distclean help

all: app
build: app

init:
	@printf '%s\n' '==> [init] Configuring the application identity in sce_sys/param.json'
	@bash tools/init-project.sh sce_sys/param.json

doctor:
	@printf '%s\n' '==> [doctor] Checking the Linux/WSL host without changing it'
	@bash tools/doctor.sh

.PHONY: host-deps
host-deps:
	@printf '%s\n' '==> [host-deps] Installing host packages (sudo apt-get) and the Python environment'
	@bash tools/install-host-dependencies.sh

test: test-unit test-integration test-performance-guards test-self-update

# Upstream sources from deps.json, with their patches/ applied.
source-deps:
	@python3 tools/deps.py fetch --group source

# The self-update helper, a payload for the console's loader, travels in the
# app's folder. It is the boilerplate's examples/self-update-helper, built with
# its own Makefile against this repository's miniz (ROOT).
SELF_UPDATE_HELPER := build/self-update/self-updater.elf
HOST_CC ?= clang

.PHONY: self-update-helper test-self-update
self-update-helper: source-deps
	@printf '%s\n' '==> [self-update] Building the helper for the payload loader'
	@bash tools/setup-native-dependencies.sh >/dev/null
	@$(MAKE) --no-print-directory -s -C $(BOILERPLATE_KITS)/self-update-helper \
		ROOT="$(CURDIR)" PS5_PAYLOAD_SDK="$(CURDIR)/.deps/native/ps5-payload-sdk" \
		OUTPUT="$(CURDIR)/$(SELF_UPDATE_HELPER)"
	@python3 tools/validate-loader-elf.py "$(SELF_UPDATE_HELPER)"

test-self-update: test-deps source-deps
	@printf '%s\n' '==> [test-self-update] Running the self-update engine against its helper'
	@mkdir -p build/tests/self-update
	@# gnu11: miniz 3.1 calls fseeko/ftello, which glibc hides under strict ISO C.
	@for name in miniz miniz_tinfl miniz_tdef miniz_zip; do \
		$(HOST_CC) -std=gnu11 -O2 -w -g -fsanitize=address,undefined \
			-c third_party/miniz/$$name.c -o build/tests/self-update/$$name.o || exit 1; \
	done
	@$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -g -fsanitize=address,undefined -fno-sanitize-recover=all \
		-Ithird_party -Iinclude -I$(BOILERPLATE_KITS)/update-check -I$(BOILERPLATE_KITS)/self-update \
		-I$(BOILERPLATE_KITS)/self-update-helper \
		tests/test_self_update.cpp $(BOILERPLATE_KITS)/self-update-helper/updater.cpp \
		$(BOILERPLATE_KITS)/self-update-helper/archive.cpp $(BOILERPLATE_KITS)/self-update-helper/files.cpp \
		build/tests/self-update/*.o -pthread $(HOST_TEST_LDFLAGS) -o build/tests/test_self_update
	@build/tests/test_self_update

test-deps:
	@printf '%s\n' '==> [test-deps] Fetching the pinned host-only GoogleTest source'
	@bash tools/setup-test-dependencies.sh >/dev/null

test-unit: $(HOST_UNIT_TEST) $(HOST_RUNTIME_TEST) $(HOST_ELEVATION_TEST)
	@printf '%s\n' '==> [test-unit] Running host-native GoogleTest application tests'
	@$(HOST_UNIT_TEST) $(GTEST_ARGS)
	@printf '%s\n' '==> [test-unit] Running C++ allocation runtime tests'
	@$(HOST_RUNTIME_TEST)
	@printf '%s\n' '==> [test-unit] Running Lapy one-host elevation client tests'
	@$(HOST_ELEVATION_TEST)

$(HOST_UNIT_TEST): include/host_session_exit.hpp include/idle_disconnect.hpp \
		include/stream_reconnect.hpp \
		tests/test_prosperolight.cpp include/moonlight_config.hpp \
		include/moonlight_performance.hpp include/moonlight_tuning.hpp \
		include/moonlight_pipeline.hpp include/decoder_overload.hpp include/loss_recovery.hpp \
		include/display_wait.hpp include/refresh_wait.hpp include/capture_latency.hpp \
		include/native_agc_output.hpp \
		include/moonlight_health.hpp \
		include/moonlight_wol.hpp src/moonlight_wol.cpp \
		include/moonlight_physical_input.hpp include/keyboard_control.hpp \
		include/moonlight_stream_input.hpp include/moonlight_touchpad_mouse.hpp include/moonlight_gyro_mouse.hpp \
		src/moonlight_config.cpp \
		include/mdns_packet.h include/moonlight_discovery.hpp src/moonlight_discovery.cpp \
		include/lan_http_report.hpp src/lan_http_report.cpp \
		include/connecting_plate.hpp src/connecting_plate.cpp \
		include/stream_overlay.hpp include/stream_canvas.hpp include/stream_panel.hpp \
		include/stream_panel_font.hpp include/host_commands.hpp include/live_bitrate.hpp include/auto_bitrate.hpp include/network_test.hpp \
		include/bitrate_preset.hpp include/bitrate_suggestion.hpp \
		include/send_text.hpp include/text_sender.hpp \
		src/native_agc_present.hpp \
		include/video_calibration.hpp include/hdr_tone_mapping.hpp \
		include/speaker_preferences.hpp include/ps5_speaker.hpp \
		include/battery_preferences.hpp include/ps5_battery_report.hpp \
		include/mic_preferences.hpp include/ps5_mic.hpp \
		tools/setup-test-dependencies.sh | test-deps source-deps
	@printf '%s\n' '==> [test-unit] Compiling the host-native GoogleTest binary'
	@mkdir -p -- $(@D)
	@gtest=$$(bash tools/setup-test-dependencies.sh); \
		$(HOST_CCACHE) $(HOST_CXX) -std=c++20 -O2 -pthread \
			-isystem "$$gtest/googletest/include" -I"$$gtest/googletest" \
			-c "$$gtest/googletest/src/gtest-all.cc" -o $(@D)/gtest-all.o; \
		$(HOST_CCACHE) $(HOST_CXX) -std=c++20 -O2 -pthread \
			-isystem "$$gtest/googletest/include" -I"$$gtest/googletest" \
			-c "$$gtest/googletest/src/gtest_main.cc" -o $(@D)/gtest-main.o; \
		$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -DPROSPEROLIGHT_PYROWAVE_PROBE=1 \
			-DPROSPEROLIGHT_POST_DECODE_FRAMEGEN=1 -DPROSPEROLIGHT_UPSCALE=1 \
			-pthread -Iinclude -Isrc \
			-Ithird_party/moonlight-common-c/src \
			-isystem "$$gtest/googletest/include" \
			tests/test_prosperolight.cpp src/moonlight_config.cpp src/moonlight_discovery.cpp \
			src/moonlight_wol.cpp src/lan_http_report.cpp src/connecting_plate.cpp \
			$(PANEL_FONT_TEST) $(@D)/gtest-all.o $(@D)/gtest-main.o \
			$(HOST_TEST_LDFLAGS) -o $@

$(HOST_RUNTIME_TEST): tests/test_cpp_runtime.cpp tooling/native/app_cpp_runtime.cpp
	@printf '%s\n' '==> [test-unit] Compiling the C++ allocation runtime test binary'
	@mkdir -p -- $(@D)
	@$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -fno-exceptions -fno-rtti \
		tests/test_cpp_runtime.cpp tooling/native/app_cpp_runtime.cpp \
		$(HOST_TEST_LDFLAGS) -o $@

$(HOST_ELEVATION_TEST): tests/test_elevation.cpp src/elevation/elevation.cpp \
		src/elevation/elevation.hpp src/elevation/protocol.hpp
	@printf '%s\n' '==> [test-unit] Compiling the Lapy one-host elevation client test'
	@mkdir -p -- $(@D)
	@$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -Isrc/elevation \
		tests/test_elevation.cpp $(HOST_TEST_LDFLAGS) -o $@

# Exercise the production NVHTTP handshake with the same pinned mbed TLS source.
.PHONY: test-host-trust
test-performance-guards: test-host-trust
test-host-trust:
	@cmake -S third_party/mbedtls -B build/tests/host-mbedtls -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5 >/dev/null
	@cmake --build build/tests/host-mbedtls --target mbedtls --parallel 4 >/dev/null
	@$(HOST_CC) -std=c11 -D_DEFAULT_SOURCE -DMBEDTLS_CONFIG_FILE='"mbedtls/mbedtls_config.h"' \
		-ffunction-sections -Wl,--gc-sections -Isrc/gamestream -Ithird_party/moonlight-common-c/src \
		-Ithird_party/mbedtls/include tests/host_trust_client.c src/gamestream/client.c src/gamestream/mini_xml.c \
		src/gamestream/server_commands.c src/gamestream/runtime_bitrate.c src/gamestream/power_actions.c src/gamestream/network_probe.c src/gamestream/host_trust.c src/gamestream/gs_http.c src/gamestream/tcp_connect.c src/gamestream/gs_log.c src/gamestream/certgen.c \
		-Lbuild/tests/host-mbedtls/library -lmbedtls -lmbedx509 -lmbedcrypto -o build/tests/host_trust_client
	@python3 tests/paired_host_tls.py build/tests/host_trust_client

test-integration:
	@printf '%s\n' '==> [test-integration] Running host tooling integration tests'
	@PYTHONPATH="$(CURDIR)/tools/test-lab/src:$(CURDIR)/tools/test-lab:$${PYTHONPATH}" python3 -m unittest discover -s tests -p 'test_*.py' -v

.PHONY: launcher-check launcher-layout-check fonts
# The launcher on the PC: behaviour checks and a picture of every state.
launcher-check:
	@printf '%s\n' '==> [launcher-check] Running the launcher against a pretend Sunshine network'
	@bash tools/render-launcher.sh build/launcher-pictures

launcher-layout-check:
	@PROSPEROLIGHT_LAYOUT_CHECK=1 bash tools/render-launcher.sh build/layout-pictures 960 540

fonts:
	@printf '%s\n' '==> [fonts] Baking the launcher fonts from the UI kit and third_party/fonts/i18n'
	@bash tools/bake-fonts.sh

.PHONY: test-stream-performance
test-stream-performance:
	@bash tools/test-stream-performance.sh

.PHONY: performance-candidates
performance-candidates:
	@bash tools/build-performance-candidates.sh

.PHONY: performance-round3-candidates
performance-round3-candidates:
	@bash tools/build-performance-candidates.sh --round3

.PHONY: test-video-lifecycle
test-video-lifecycle:
	@mkdir -p build/tests
	@$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -Iinclude -fsanitize=address,undefined -fno-sanitize-recover=all tests/test_video_stream_requirements.cpp -o build/tests/video_stream_requirements
	@build/tests/video_stream_requirements
	@$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -Iinclude -fsanitize=address,undefined -fno-sanitize-recover=all tests/test_video_stream_policy.cpp -o build/tests/video_stream_policy
	@build/tests/video_stream_policy

# The stream panel draws with the UI kit's SDF font (include/stream_panel_font.hpp).
PANEL_FONT_TEST := -Ithird_party/ps5-homebrew-ui/src third_party/ps5-homebrew-ui/src/gfx/font.cpp

.PHONY: test-performance-guards
test-performance-guards: test-video-lifecycle | source-deps
	@mkdir -p build/tests
	@$(HOST_CC) -std=c11 -Isrc/gamestream -Iplatform/ps5 -Ithird_party/mbedtls/include \
		-Ithird_party/moonlight-common-c/src tests/test_host_app_switch.c src/gamestream/app_switch.c \
		-o build/tests/host_app_switch
	@build/tests/host_app_switch
	@clang -std=c11 -D_DEFAULT_SOURCE -DUSE_MBEDTLS -O2 -c third_party/moonlight-common-c/src/FakeCallbacks.c \
		-Ithird_party/moonlight-common-c/src -Ithird_party/moonlight-common-c/enet/include \
		-Ithird_party/mbedtls/include -o build/tests/fake_callbacks.o
	@$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -pthread -Wno-unused-function -Wno-missing-field-initializers \
		-Iinclude -Isrc -Iplatform/ps5 \
		-Ithird_party/opus/include -Ithird_party/mbedtls/include -Ithird_party/moonlight-common-c/src \
		tests/test_decoder_pipeline.cpp build/tests/fake_callbacks.o $(PANEL_FONT_TEST) $(HOST_TEST_LDFLAGS) \
		-o build/tests/decoder_pipeline
	@build/tests/decoder_pipeline
	@$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -pthread -Wno-unused-function -Wno-missing-field-initializers \
		-DPROSPEROLIGHT_LOSS_RECOVERY_H264=2 -DPROSPEROLIGHT_LOSS_RECOVERY_HEVC=1 -Iinclude -Isrc -Iplatform/ps5 \
		-Ithird_party/opus/include -Ithird_party/mbedtls/include -Ithird_party/moonlight-common-c/src \
		tests/test_decoder_pipeline.cpp build/tests/fake_callbacks.o $(PANEL_FONT_TEST) $(HOST_TEST_LDFLAGS) \
		-o build/tests/decoder_pipeline_recovery
	@build/tests/decoder_pipeline_recovery
	@$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -pthread -Wno-unused-function -Wno-missing-field-initializers \
		-Iinclude -Isrc -Iplatform/ps5 \
		-Ithird_party/opus/include -Ithird_party/mbedtls/include -Ithird_party/moonlight-common-c/src \
		tests/test_controllers.cpp tests/test_primary_controller.cpp src/moonlight_config.cpp $(PANEL_FONT_TEST) $(HOST_TEST_LDFLAGS) \
		-o build/tests/controllers
	@build/tests/controllers
	@$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -pthread -Iinclude -Ithird_party/moonlight-common-c/src \
		tests/test_waveform.cpp src/ps5_waveform.cpp src/ps5_waveform_policy.cpp $(HOST_TEST_LDFLAGS) -o build/tests/waveform
	@build/tests/waveform
	@$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -g -fsanitize=address,undefined -fno-sanitize-recover=all -Iinclude \
		tests/test_audio_buffer.cpp $(HOST_TEST_LDFLAGS) -o build/tests/audio_buffer
	@build/tests/audio_buffer
	@$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -g -fsanitize=thread -pthread -Wno-unused-function \
		-Wno-missing-field-initializers -Iinclude -Isrc -Iplatform/ps5 -Ithird_party/opus/include \
		-Ithird_party/mbedtls/include -Ithird_party/moonlight-common-c/src \
		tests/test_audio_playout.cpp $(PANEL_FONT_TEST) $(HOST_TEST_LDFLAGS) -o build/tests/audio_playout
	@build/tests/audio_playout
	@$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -pthread -Iinclude -Ithird_party/moonlight-common-c/src \
		tests/test_speaker.cpp src/ps5_speaker.cpp $(HOST_TEST_LDFLAGS) -o build/tests/speaker
	@build/tests/speaker
	@for profile in 0 1 2; do \
		$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -pthread -Iinclude \
			-DPROSPEROLIGHT_HAPTICS_PROFILE=$$profile tests/test_waveform_policy.cpp \
			src/ps5_waveform_policy.cpp $(HOST_TEST_LDFLAGS) -o build/tests/waveform-policy-$$profile && \
			build/tests/waveform-policy-$$profile || exit 1; \
	done
	@clang -std=c11 -D_DEFAULT_SOURCE -O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -fvisibility=hidden \
		tests/test_socket_metrics.c -Wl,--gc-sections -o build/tests/socket_metrics
	@build/tests/socket_metrics
	@clang -std=c11 -D_DEFAULT_SOURCE -O2 -Wall -Wextra -Werror \
		tests/test_tcp_connect.c -o build/tests/tcp_connect
	@build/tests/tcp_connect
	@$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -Iinclude -Ithird_party/moonlight-common-c/src \
		tests/test_stream_network.cpp $(HOST_TEST_LDFLAGS) -o build/tests/stream_network
	@build/tests/stream_network
	@clang -std=c11 -D_DEFAULT_SOURCE -DPS5_THREAD_PLACEMENT_HOST_TEST -O2 -Wall -Wextra -Werror \
		tests/test_thread_placement.c -o build/tests/thread_placement
	@build/tests/thread_placement
	@$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -Wno-unused-function -Iinclude -Isrc \
		tests/test_presentation_lifetime.cpp $(PANEL_FONT_TEST) $(HOST_TEST_LDFLAGS) \
		-o build/tests/presentation_lifetime
	@build/tests/presentation_lifetime
	@$(HOST_CXX) $(HOST_TEST_CXXFLAGS) -pthread -Wno-unused-function -Wno-missing-field-initializers \
		-DVIDEO_SLICES_PER_FRAME=$(VIDEO_SLICES_PER_FRAME) \
		-DDECODER_PIPELINE_DEPTH=$(DECODER_PIPELINE_DEPTH) \
		-DDECODER_CPU_PRIORITY=$(DECODER_CPU_PRIORITY) -DINPUT_POLL_US=$(INPUT_POLL_US) \
		-Iinclude -Isrc -Iplatform/ps5 -Ithird_party/opus/include -Ithird_party/mbedtls/include \
		-Ithird_party/moonlight-common-c/src \
		tests/test_performance_summary.cpp src/stream_network.cpp $(PANEL_FONT_TEST) $(HOST_TEST_LDFLAGS) \
		-o build/tests/performance_summary
	@build/tests/performance_summary | python3 -c 'import json,sys; r=json.load(sys.stdin); assert r["schema"]==3 and r["present_overlap"]==1 and r["presented"]==95 and r["refresh_x100"]==11988 and r["client_refresh_x100"]==11988; t=r["timings_us"]; assert t["decode"]["count"]==100 and t["decode"]["mean"]==3000; assert t["receive_to_enqueue"]["mean"]==3000 and r["reassembly_invalid_samples"]==1; assert len(t)==20; assert r["fec_simd"]==1 and r["opus_simd"]==1 and r["flip_poll_us"]==200 and "input_poll_us" in r and "requested_slices_per_frame" in r; assert r["performance_detail"]==1 and r["stream_bytes"]==123456 and r["flip_queries"]==7 and r["flip_sleeps"]==3; assert t["agc_prepare"]["mean"]==150 and t["agc_cache_flush"]["mean"]==50 and t["agc_submit"]["mean"]==250 and t["flush"]["mean"]==1250 and t["completion_wait"]["mean"]==500 and t["ready_to_present"]["mean"]==100; assert r["decoded"]==99 and r["not_displayed"]==4 and r["network_frame_gaps"]==2 and r["decoder_frame_gaps"]==30; assert r["decoder_mode"]=="adaptive" and r["decoder_pipeline_depth"]==3 and r["decoder_drain"]==1 and r["drain_calls"]==40 and r["decoder_cores"]==5 and r["decoder_cpu_affinity"]==1023; assert r["placement_applied"]==11 and r["placement_failed"]==1 and r["receive_placement_verified"]==1024; assert r["vsync_requested"]==1 and r["vsync_active"]==1 and r["flip_events_active"]==1 and r["flip_event_wakeups"]==2; c=r["capture_to_display"]; assert c["supported"] and c["rejected"]==0 and [c[k]["mean"] for k in ("total_us","uncertainty_us","pc_us","network_us","decode_us","display_wait_us")]==[18000,400,5000,4000,3000,6000]; assert r["controllers_peak"]==3 and r["controller_arrivals"]==2 and r["controller_removals"]==1 and r["controller_open_errors"]==4 and r["controller_send_errors"]==5 and r["user_scan_errors"]==6; print("Performance JSON / partial-write failure checks PASS")'

# Everything in deps.json; tools/deps.py and docs/DEPENDENCIES.md explain the rest.
deps:
	@printf '%s\n' '==> [deps] Fetching every dependency declared in deps.json'
	@python3 tools/deps.py fetch
	@bash tools/setup-native-dependencies.sh
	@bash tools/setup-pacbrew-dependencies.sh --environment

deps-verify:
	@python3 tools/deps.py verify

deps-outdated:
	@python3 tools/deps.py outdated

# make deps-update NAME=mbedtls [TO=v3.6.5], or NAME=all for every tracked entry.
deps-update:
	@[ -n "$(NAME)" ] || { echo 'usage: make deps-update NAME=<dependency>|all [TO=<version>]' >&2; exit 2; }
	@python3 tools/deps.py update $(if $(filter all,$(NAME)),--all,$(NAME)) $(if $(TO),--to $(TO))

# The source archive a release carries: this repository and every fetched source tree.
deps-bundle:
	@python3 tools/deps.py bundle dist/ProsperoLight-source.tar.gz

pacbrew:
	@printf '%s\n' '==> [pacbrew] Fetching the pinned prebuilt ports sysroot'
	@bash tools/setup-pacbrew-dependencies.sh --all

pacbrew-list:
	@printf '%s\n' '==> [pacbrew] Listing available pkg-config modules'
	@bash tools/setup-pacbrew-dependencies.sh --list

assets-check:
	@printf '%s\n' '==> [assets] Validating icon, backgrounds, and selection audio'
	@bash tools/validate-assets.sh

libc:
	@printf '%s\n' '==> [libc] Rebuilding and verifying the clean-room runtime'
	@bash tools/rebuild-libc.sh

$(RUNTIME): $(RUNTIME_INPUTS)
	@printf '%s\n' '==> [libc] Generating the missing or outdated runtime'
	@bash tools/rebuild-libc.sh

app: $(RUNTIME) $(STREAM_ARCHIVES)
	@bash tools/build-stream-deps.sh --ensure
	@printf '%s\n' '==> [app] Compiling, linking, signing, and assembling the app folder'
	@bash tools/build.sh Folder

stream-deps: $(STREAM_ARCHIVES)
	@bash tools/build-stream-deps.sh --ensure

$(STREAM_ARCHIVES) &: $(STREAM_INPUTS)
	@printf '%s\n' '==> [stream] Building pinned Moonlight, mbedTLS, and Opus archives'
	@bash tools/build-stream-deps.sh --ensure

deploy:
	@printf '%s\n' '==> [deploy] Building and publishing the app folder over FTP'
	@bash tools/deploy.sh

undeploy:
	@printf '%s\n' '==> [undeploy] Removing staged development files for this title over FTP'
	@bash tools/deploy.sh undeploy

format:
	@printf '%s\n' '==> [format] Formatting C and C++ sources'
	@bash tools/run_clang_format.sh

format-check:
	@printf '%s\n' '==> [format] Checking C and C++ formatting'
	@bash tools/run_clang_format.sh --check

tidy:
	@printf '%s\n' '==> [tidy] Running Clang static analysis'
	@bash tools/run_clang_tidy.sh

lint:
	@printf '%s\n' '==> [lint] Running source, metadata, and shell checks'
	@bash tools/lint.sh

check: lint test app

clean:
	@printf '%s\n' '==> [clean] Removing generated build outputs'
	@rm -rf -- build dist
	@rm -f -- $(RUNTIME)

distclean: clean
	@printf '%s\n' '==> [distclean] Removing fetched dependencies and download caches'
	@python3 tools/deps.py clean
	@rm -rf -- .deps

help:
	@printf '%s\n' \
	  'make                 Generate libc.prx and build the Hello World folder' \
	  'make init TITLE_ID=PPSA12345 APP_NAME="My App"  Configure app identity' \
	  'make doctor          Check required and optional Linux/WSL tools' \
	  'make host-deps       Install host packages (Ubuntu/Debian) and .deps/python' \
	  'make test            Run all host unit and integration tests' \
	  'make test-deps       Fetch verified host-only GoogleTest source' \
	  'make test-unit       Run host-native GoogleTest application tests' \
	  'make test-integration  Run host tooling integration tests' \
	  'make deps            Fetch every dependency pinned in deps.json' \
	  'make deps-verify     Check fetched dependencies against deps.json' \
	  'make deps-outdated   List dependencies with a newer upstream version' \
	  'make deps-update NAME=<name>|all [TO=<version>]  Move dependencies and rewrite deps.json' \
	  'make deps-bundle     Write dist/ProsperoLight-source.tar.gz with every fetched source' \
	  'make pacbrew         Fetch the pinned PacBrew ports sysroot' \
	  'make pacbrew-list    List PacBrew pkg-config module names' \
	  'make assets-check    Validate the current presentation assets' \
	  'make launcher-check  Run the launcher on the PC and write a picture of every state' \
	  'make fonts           Bake the launcher fonts from the UI kit typefaces' \
	  'make libc            Force a deterministic runtime/libc.prx rebuild' \
	  'make format          Apply the shared Clang formatting policy' \
	  'make format-check    Check formatting without modifying files' \
	  'make tidy            Run the shared Clang static-analysis policy' \
	  'make lint            Run format, tidy, metadata, and shell checks' \
	  'make check           Run lint and build the skeleton app' \
	  'make deploy PS5_HOST=<address>  Build and FTP-deploy the app folder' \
	  'make undeploy PS5_HOST=<address>  Remove this title from /data/homebrew' \
	  'Build variables:     APP_DEFINITIONS, APP_INCLUDE_PATHS, APP_STATIC_ARCHIVES, APP_RUNTIME_MODULES' \
	  'PacBrew variables:   PACBREW_PACKAGES, PACBREW_INCLUDE_PATHS, PACBREW_STATIC_ARCHIVES' \
	  'Build speed:         USE_CCACHE=1 compiles through ccache' \
	  'Diagnostics:         LAN_TELEMETRY=1 enables the optional port-8767 development sink' \
	  '                     POST_DECODE_FRAMEGEN=1 enables 1080p60 4:2:0 frame generation' \
	  '                     LSFG=0 omits LSFG while keeping the other frame generation modes' \
	  '                     UPSCALE=off omits 4K upscaling. auto, linear, cas, fsr or luma set its default' \
	  '                     UPSCALE_SHARPNESS=0..100 and UPSCALE_DEBAND=0|1 set the default adjustments' \
	  '                     PYROWAVE_PROBE=1 adds 60/120 Hz tests and predictive pans' \
	  'Deploy variables:    FTP_PORT=2121, DEPLOY_DRY_RUN=0|1' \
	  'Local defaults:      Copy .env.example to the ignored .env file' \
	  'make clean           Remove build/, dist/, and generated libc.prx' \
	  'make distclean       Also remove the ignored .deps/ cache'

# The controller haptics and PyroWave transport patches live in patches/moonlight-common-c/.
$(HOST_UNIT_TEST) test-integration test-stream-performance test-performance-guards: | source-deps

# The app folder carries the helper that installs the next release.
app: self-update-helper

.PHONY: test-lab-test
test-lab-test:
	@PYTHONPATH="$(CURDIR)/tools/test-lab/src:$(CURDIR)/tools/test-lab:$${PYTHONPATH}" python3 -m unittest discover -s tests -p 'test_test_lab*.py' -v
	@PYTHONPATH="$(CURDIR)/tools/test-lab/src:$(CURDIR)/tools/test-lab:$${PYTHONPATH}" python3 -m unittest discover -s tests -p 'test_decoder_benchmark.py' -v
	@PYTHONPATH="$(CURDIR)/tools/test-lab/src:$(CURDIR)/tools/test-lab:$${PYTHONPATH}" python3 -m unittest discover -s tests -p 'test_pacing_test_tools.py' -v
