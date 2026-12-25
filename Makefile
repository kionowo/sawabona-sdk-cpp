# Sawabona C++ SDK — build + test.
#
# An idiomatic facade over the C SDK (sibling repo sawabona-sdk-c), which itself
# binds the shared proof kernel through libsawabona_proof_ffi. Reusing the C
# client keeps the proof + HTTP + cache logic single-sourced.

# The C SDK checkout this one wraps, and the C SDK release it is built and
# shipped with: the release archives carry that C SDK's library and headers.
C_SDK_DIR        ?= ../sawabona-sdk-c
C_SDK_VERSION    ?= 0.1.0
SDK_VERSION      := $(shell cat VERSION)

# Where the proof kernel comes from, FFI_FROM:
#   release (default)  the prebuilt sawabona-proof-ffi-v$(FFI_VERSION) release,
#                      fetched and checked by scripts/fetch-ffi.sh into
#                      $(FFI_PREFIX) (third_party/sawabona-proof-ffi)
#   local              an already extracted release archive at $(FFI_PREFIX),
#                      used as it is
#   engine             built with cargo from the `sawabona` checkout at
#                      $(SAWABONA_FFI_DIR), as before the kernel was released
# The C SDK is built against the same kernel.
FFI_VERSION      ?= 0.1.0
FFI_FROM         ?= release
FFI_PREFIX       ?= third_party/sawabona-proof-ffi
# The engine checkout. The tests read the conformance vectors and the offline
# token KAT from it whatever FFI_FROM says; FFI_FROM=engine also builds the
# kernel there.
SAWABONA_FFI_DIR ?= ../sawabona
ifeq ($(FFI_FROM),engine)
# The engine's own target directory: its dependencies are already compiled
# there, and /tmp is often a small tmpfs that a Rust build fills.
FFI_TARGET       ?= $(abspath $(SAWABONA_FFI_DIR))/target
FFI_LIBDIR       ?= $(FFI_TARGET)/release
FFI_INCDIR       ?= $(SAWABONA_FFI_DIR)/sawabona-proof-ffi/include
C_SDK_FFI        := FFI_FROM=engine FFI_TARGET=$(FFI_TARGET)
else ifneq ($(filter release local,$(FFI_FROM)),)
FFI_LIBDIR       ?= $(abspath $(FFI_PREFIX))/lib
FFI_INCDIR       ?= $(abspath $(FFI_PREFIX))/include
# The kernel this repository fetched, handed to the C SDK as it is.
C_SDK_FFI        := FFI_FROM=local FFI_PREFIX=$(abspath $(FFI_PREFIX))
else
$(error FFI_FROM must be release, local or engine, not '$(FFI_FROM)')
endif
C_SDK_MAKE := $(MAKE) -C $(C_SDK_DIR) $(C_SDK_FFI) FFI_LIBDIR=$(FFI_LIBDIR) \
    FFI_INCDIR=$(abspath $(FFI_INCDIR)) SAWABONA_FFI_DIR=$(abspath $(SAWABONA_FFI_DIR))

CXX     ?= c++
CC       ?= gcc
CXXFLAGS ?= -std=c++17 -Wall -Wextra -O2 -Iinclude -I$(C_SDK_DIR)/include
PKG_CFLAGS := $(shell pkg-config --cflags libcurl libcjson libsodium)
PKG_LIBS   := $(shell pkg-config --libs libcurl libcjson libsodium)
FFI_LINK   := -L$(FFI_LIBDIR) -lsawabona_proof_ffi -Wl,-rpath,$(FFI_LIBDIR)

BUILD := build

# GCC 12's ASan can spin forever under this kernel's high mmap ASLR entropy, so ASan binaries run with ASLR off where setarch allows it.
ASAN_RUN := $(shell setarch $$(uname -m) -R true >/dev/null 2>&1 && echo "setarch $$(uname -m) -R")

.PHONY: all ffi c-sdk dist consumer-smoke test test-trust test-offline test-transplant test-url test-transport test-leak test-revocation clean
all: $(BUILD)/libsawabona_cpp.a

# Get the kernel C ABI: the checked release archive by default (the C SDK
# then copies its header), or a cargo build in the sawabona repository.
ffi:
ifeq ($(FFI_FROM),release)
	scripts/fetch-ffi.sh $(FFI_VERSION) $(FFI_PREFIX)
endif

# Build the C SDK against that kernel.
c-sdk: ffi
	$(C_SDK_MAKE) ffi
	$(C_SDK_MAKE)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/sawabona.o: src/sawabona.cpp include/sawabona.hpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/libsawabona_cpp.a: $(BUILD)/sawabona.o
	$(AR) rcs $@ $<

$(BUILD)/test_kat: test/test_kat.cpp $(BUILD)/libsawabona_cpp.a c-sdk | $(BUILD)
	$(CXX) $(CXXFLAGS) $(PKG_CFLAGS) test/test_kat.cpp $(BUILD)/libsawabona_cpp.a \
	    $(C_SDK_DIR)/build/libsawabona.a -o $@ $(FFI_LINK) $(PKG_LIBS)

# The hosted engine's embedded key, strict-by-default construction, and every
# development opt-in refused when SAWABONA_ENVIRONMENT says production.
$(BUILD)/test_trust_anchor: test/test_trust_anchor.cpp $(BUILD)/libsawabona_cpp.a c-sdk | $(BUILD)
	$(CXX) $(CXXFLAGS) $(PKG_CFLAGS) test/test_trust_anchor.cpp $(BUILD)/libsawabona_cpp.a \
	    $(C_SDK_DIR)/build/libsawabona.a -o $@ $(FFI_LINK) $(PKG_LIBS)

test-trust: c-sdk $(BUILD)/test_trust_anchor
	$(BUILD)/test_trust_anchor

# The concurrent_replay scenario is the C suite's: the buffer lives in the C
# SDK, so one mock serves the C, C++ and Ada suites alike.
$(BUILD)/interleave_mock.o: $(C_SDK_DIR)/test/interleave_mock.c $(C_SDK_DIR)/test/interleave_mock.h c-sdk | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -O2 -I$(C_SDK_DIR)/include $(PKG_CFLAGS) -c $< -o $@

$(BUILD)/test_replay: test/test_replay.cpp $(BUILD)/interleave_mock.o $(BUILD)/libsawabona_cpp.a c-sdk | $(BUILD)
	$(CXX) $(CXXFLAGS) -I$(C_SDK_DIR)/test $(PKG_CFLAGS) test/test_replay.cpp $(BUILD)/interleave_mock.o \
	    $(BUILD)/libsawabona_cpp.a $(C_SDK_DIR)/build/libsawabona.a -o $@ $(FFI_LINK) $(PKG_LIBS)

# The cross-licence transplant, through the facade. The seeding is the C
# suite's transplant_mock.c, so C, C++ and Ada run the same scenario.
$(BUILD)/transplant_mock.o: $(C_SDK_DIR)/test/transplant_mock.c $(C_SDK_DIR)/test/transplant_mock.h c-sdk | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -O2 -I$(C_SDK_DIR)/include -I$(C_SDK_DIR)/test $(PKG_CFLAGS) -c $< -o $@

$(BUILD)/test_transplant: test/test_transplant.cpp $(BUILD)/transplant_mock.o $(BUILD)/libsawabona_cpp.a c-sdk | $(BUILD)
	$(CXX) $(CXXFLAGS) -I$(C_SDK_DIR)/test $(PKG_CFLAGS) test/test_transplant.cpp $(BUILD)/transplant_mock.o \
	    $(BUILD)/libsawabona_cpp.a $(C_SDK_DIR)/build/libsawabona.a -o $@ $(FFI_LINK) $(PKG_LIBS)

# The shared conformance vectors. The mock engine is the C suite's; it seals the
# key-binding case's cache entry with transplant_mock.o, so both are linked.
$(BUILD)/conformance_mock.o: $(C_SDK_DIR)/test/conformance_mock.c \
    $(C_SDK_DIR)/test/conformance_mock.h | $(BUILD)
	$(CC) -std=c11 -O2 -I$(C_SDK_DIR)/include -I$(C_SDK_DIR)/test $(PKG_CFLAGS) \
	    -c $(C_SDK_DIR)/test/conformance_mock.c -o $@

$(BUILD)/test_conformance: test/test_conformance.cpp $(BUILD)/conformance_mock.o \
    $(BUILD)/transplant_mock.o $(BUILD)/libsawabona_cpp.a c-sdk | $(BUILD)
	$(CXX) $(CXXFLAGS) -I$(C_SDK_DIR)/test $(PKG_CFLAGS) test/test_conformance.cpp \
	    $(BUILD)/conformance_mock.o $(BUILD)/transplant_mock.o $(BUILD)/libsawabona_cpp.a \
	    $(C_SDK_DIR)/build/libsawabona.a -o $@ $(FFI_LINK) $(PKG_LIBS)

test-conformance: c-sdk $(BUILD)/test_conformance
	$(BUILD)/test_conformance

test-transplant: c-sdk $(BUILD)/test_transplant
	$(BUILD)/test_transplant

# A refusal drops the licence and its cleanup failure travels with it, through
# the facade. Seeded with the C suite's transplant_mock.c.
$(BUILD)/test_revocation: test/test_revocation.cpp $(BUILD)/transplant_mock.o $(BUILD)/libsawabona_cpp.a c-sdk | $(BUILD)
	$(CXX) $(CXXFLAGS) -I$(C_SDK_DIR)/test $(PKG_CFLAGS) test/test_revocation.cpp $(BUILD)/transplant_mock.o \
	    $(BUILD)/libsawabona_cpp.a $(C_SDK_DIR)/build/libsawabona.a -o $@ $(FFI_LINK) $(PKG_LIBS)

test-revocation: c-sdk $(BUILD)/test_revocation
	$(BUILD)/test_revocation

# The server-URL policy, through the facade. The table is the C suite's, so the
# C, C++ and Ada suites run the same cases.
$(BUILD)/server_url_cases.o: $(C_SDK_DIR)/test/server_url_cases.c $(C_SDK_DIR)/test/server_url_cases.h c-sdk | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -O2 -I$(C_SDK_DIR)/include -I$(C_SDK_DIR)/test $(PKG_CFLAGS) -c $< -o $@

$(BUILD)/test_server_url: test/test_server_url.cpp $(BUILD)/server_url_cases.o $(BUILD)/libsawabona_cpp.a c-sdk | $(BUILD)
	$(CXX) $(CXXFLAGS) -I$(C_SDK_DIR)/test $(PKG_CFLAGS) test/test_server_url.cpp $(BUILD)/server_url_cases.o \
	    $(BUILD)/libsawabona_cpp.a $(C_SDK_DIR)/build/libsawabona.a -o $@ $(FFI_LINK) $(PKG_LIBS)

test-url: c-sdk $(BUILD)/test_server_url
	$(BUILD)/test_server_url

# The transport guarantee, through the facade. The socket plumbing is the C
# suite's transport_probe.c, so C, C++ and Ada watch the same thing.
$(BUILD)/transport_probe.o: $(C_SDK_DIR)/test/transport_probe.c $(C_SDK_DIR)/test/transport_probe.h c-sdk | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -O2 -I$(C_SDK_DIR)/include -I$(C_SDK_DIR)/test $(PKG_CFLAGS) -c $< -o $@

$(BUILD)/test_transport: test/test_transport.cpp $(BUILD)/transport_probe.o $(BUILD)/libsawabona_cpp.a c-sdk | $(BUILD)
	$(CXX) $(CXXFLAGS) -I$(C_SDK_DIR)/test $(PKG_CFLAGS) test/test_transport.cpp $(BUILD)/transport_probe.o \
	    $(BUILD)/libsawabona_cpp.a $(C_SDK_DIR)/build/libsawabona.a -o $@ $(FFI_LINK) $(PKG_LIBS)

test-transport: c-sdk $(BUILD)/test_transport
	$(BUILD)/test_transport

# The offline licence token through the facade, against the engine's
# Known-Answer Test read from the sawabona checkout (never transcribed; a
# missing file fails), plus the README's list of codes.
OFFLINE_KAT := $(SAWABONA_FFI_DIR)/docs/security/offline_token_kat.json
$(BUILD)/test_offline_token: test/test_offline_token.cpp $(BUILD)/libsawabona_cpp.a c-sdk | $(BUILD)
	$(CXX) $(CXXFLAGS) $(PKG_CFLAGS) test/test_offline_token.cpp $(BUILD)/libsawabona_cpp.a \
	    $(C_SDK_DIR)/build/libsawabona.a -o $@ $(FFI_LINK) $(PKG_LIBS)

test-offline: c-sdk $(BUILD)/test_offline_token
	$(BUILD)/test_offline_token $(OFFLINE_KAT) README.md

# test_plan_tier checks the facade does not drop the commercial level when it
# converts a C validation into the C++ one.
$(BUILD)/test_plan_tier: test/test_plan_tier.cpp $(BUILD)/libsawabona_cpp.a c-sdk | $(BUILD)
	$(CXX) $(CXXFLAGS) $(PKG_CFLAGS) test/test_plan_tier.cpp $(BUILD)/libsawabona_cpp.a \
	    $(C_SDK_DIR)/build/libsawabona.a -o $@ $(FFI_LINK) $(PKG_LIBS)

# The leak scenarios are the C suite's too. Everything is compiled
# under AddressSanitizer — including the C client, from source rather than from
# the archive — so LeakSanitizer can name the function that lost an allocation
# instead of reporting an anonymous block.
$(BUILD)/sawabona_asan.o: $(C_SDK_DIR)/src/sawabona.c c-sdk | $(BUILD)
	$(CC) -std=c11 -g -O1 -fsanitize=address -fno-omit-frame-pointer \
	    -I$(C_SDK_DIR)/include $(PKG_CFLAGS) -c $< -o $@

$(BUILD)/validate_leak_mock_asan.o: $(C_SDK_DIR)/test/validate_leak_mock.c \
    $(C_SDK_DIR)/test/validate_leak_mock.h c-sdk | $(BUILD)
	$(CC) -std=c11 -g -O1 -fsanitize=address -fno-omit-frame-pointer \
	    -I$(C_SDK_DIR)/include $(PKG_CFLAGS) -c $< -o $@

$(BUILD)/test_validate_leak: test/test_validate_leak.cpp src/sawabona.cpp \
    $(BUILD)/sawabona_asan.o $(BUILD)/validate_leak_mock_asan.o c-sdk | $(BUILD)
	$(CXX) -std=c++17 -g -O1 -fsanitize=address -fno-omit-frame-pointer -Wall -Wextra \
	    -Iinclude -I$(C_SDK_DIR)/include -I$(C_SDK_DIR)/test $(PKG_CFLAGS) \
	    test/test_validate_leak.cpp src/sawabona.cpp \
	    $(BUILD)/sawabona_asan.o $(BUILD)/validate_leak_mock_asan.o \
	    -o $@ $(FFI_LINK) $(PKG_LIBS)

test-leak: $(BUILD)/test_validate_leak
	ASAN_OPTIONS=detect_leaks=1 $(ASAN_RUN) $(BUILD)/test_validate_leak

test: $(BUILD)/test_kat $(BUILD)/test_trust_anchor $(BUILD)/test_replay $(BUILD)/test_plan_tier $(BUILD)/test_transplant $(BUILD)/test_server_url $(BUILD)/test_transport $(BUILD)/test_validate_leak $(BUILD)/test_revocation $(BUILD)/test_offline_token
	$(BUILD)/test_kat
	$(BUILD)/test_trust_anchor
	$(BUILD)/test_offline_token $(OFFLINE_KAT) README.md
	$(BUILD)/test_replay
	$(BUILD)/test_plan_tier
	$(BUILD)/test_transplant
	$(BUILD)/test_revocation
	$(BUILD)/test_server_url
	$(BUILD)/test_transport
	ASAN_OPTIONS=detect_leaks=1 $(ASAN_RUN) $(BUILD)/test_validate_leak

# The release archive for this machine, under dist/: this facade's header and
# static library, the C SDK's (from $(C_SDK_DIR), which must be at release
# $(C_SDK_VERSION)), the kernel's header and libraries, pkg-config files and
# CMake packages. Packs the fetched release kernel only (FFI_FROM=release).
dist: c-sdk all
	scripts/package.sh $(SDK_VERSION) $(C_SDK_VERSION) $(C_SDK_DIR) $(FFI_PREFIX)

# Extracts the archive in a clean directory and builds examples/ against it
# with pkg-config and with CMake, the commands the README gives.
consumer-smoke:
	scripts/consumer-smoke.sh dist/sawabona-sdk-cpp-$(SDK_VERSION)-*.tar.gz

clean:
	rm -rf $(BUILD) dist
