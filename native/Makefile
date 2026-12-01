CC = gcc
# Fresh builds default to 64-bit. Later bare make/test calls keep the last ABI.
ARCH ?= $(shell if test -f .build-config; then head -n 1 .build-config; else printf '64'; fi)
CFLAGS += -std=c11 -O2 -g
ifeq ($(ARCH),32)
TOOL := $(abspath ../toolchain)
LOCAL_LIB := $(TOOL)/usr/lib32
LOCAL_GCC := $(TOOL)/usr/lib/gcc/x86_64-linux-gnu/13/32
CPPFLAGS += -I$(TOOL)/usr/include -I$(TOOL)/usr/include/x86_64-linux-gnu -I/usr/include/x86_64-linux-gnu
CFLAGS += -m32
LDFLAGS += -m32 -B$(LOCAL_LIB)/ -B$(LOCAL_GCC)/ -L$(LOCAL_LIB)
else ifeq ($(ARCH),64)
CFLAGS += -m64
LDFLAGS += -m64
else
$(error ARCH must be 32 or 64)
endif
SOURCES = codec_runtime.c portable_model.c model_layout.h model_state.h archive_header.h archive.c

# Preserve the stamp timestamp when the compiler configuration is unchanged.
.PHONY: FORCE
FORCE:

quote = '$(subst ','"'"',$(1))'
.build-config: FORCE
	@printf '%s\n' $(call quote,$(ARCH)) $(call quote,$(CC)) $(call quote,$(CPPFLAGS)) $(call quote,$(CFLAGS)) $(call quote,$(LDFLAGS)) > $@.tmp
	@cmp -s $@.tmp $@ || mv $@.tmp $@
	@rm -f $@.tmp

.PHONY: all test
all: boa boa-decoder boa-encoder
.DEFAULT_GOAL := all

boa-decoder: decoder.c $(SOURCES) Makefile .build-config
	@if test -f '$(LOCAL_LIB)/libc_nonshared.a'; then printf '%s\n' 'OUTPUT_FORMAT(elf32-i386)' 'GROUP ( /lib32/libc.so.6 $(LOCAL_LIB)/libc_nonshared.a AS_NEEDED ( /lib/ld-linux.so.2 ) )' > '$(LOCAL_LIB)/libc.so'; fi
	$(CC) $(CPPFLAGS) $(CFLAGS) decoder.c $(LDFLAGS) -o $@

test: all
	python3 ../tests/native_cli.py
	python3 ../tests/combined_cli.py
	python3 ../tests/unified_decodes.py

boa-encoder: encoder.c range_encoder.h model_state.h encode_model.h $(SOURCES) Makefile .build-config boa-decoder
	$(CC) $(CPPFLAGS) $(CFLAGS) encoder.c $(LDFLAGS) -o $@

.PHONY: test-encoder
test-encoder: all
	python3 ../tests/encoder_compat.py

boa: boa.c copy_mixer.h archive_index.h archive_extract.h file_selection.h archive_edit.h encoder.c decoder.c range_encoder.h model_state.h encode_model.h $(SOURCES) Makefile .build-config boa-decoder
	$(CC) $(CPPFLAGS) $(CFLAGS) boa.c $(LDFLAGS) -o $@

.PHONY: test-parity
test-parity: all
	python3 ../tests/archive_parity.py
