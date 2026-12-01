CC = gcc
TOOL := $(abspath ../toolchain)
LOCAL_LIB := $(TOOL)/usr/lib32
LOCAL_GCC := $(TOOL)/usr/lib/gcc/x86_64-linux-gnu/13/32
CPPFLAGS += -I$(TOOL)/usr/include -I$(TOOL)/usr/include/x86_64-linux-gnu -I/usr/include/x86_64-linux-gnu
CFLAGS += -m32 -fno-strict-aliasing -fwrapv -O1 -g
LDFLAGS += -m32 -no-pie -B$(LOCAL_LIB)/ -B$(LOCAL_GCC)/ -L$(LOCAL_LIB)
SOURCES = codec_runtime.c archive.c model_generated.c model_prototypes.h model_layout.h initial_data.h

.PHONY: all test
all: boa boa-decoder boa-encoder

boa-decoder: decoder.c $(SOURCES) Makefile
	@if test -f '$(LOCAL_LIB)/libc_nonshared.a'; then printf '%s\n' 'OUTPUT_FORMAT(elf32-i386)' 'GROUP ( /lib32/libc.so.6 $(LOCAL_LIB)/libc_nonshared.a AS_NEEDED ( /lib/ld-linux.so.2 ) )' > '$(LOCAL_LIB)/libc.so'; fi
	$(CC) $(CPPFLAGS) $(CFLAGS) decoder.c $(LDFLAGS) -o $@

test: all
	python3 ../tests/native_cli.py
	python3 ../tests/combined_cli.py
	python3 ../tests/unified_decodes.py

boa-encoder: encoder.c range_encoder.h model_state.h encode_model.h $(SOURCES) Makefile boa-decoder
	$(CC) $(CPPFLAGS) $(CFLAGS) encoder.c $(LDFLAGS) -o $@

.PHONY: test-encoder
test-encoder: all
	python3 ../tests/encoder_compat.py

boa: boa.c archive_index.h archive_extract.h file_selection.h archive_edit.h encoder.c decoder.c range_encoder.h model_state.h encode_model.h $(SOURCES) Makefile boa-decoder
	$(CC) $(CPPFLAGS) $(CFLAGS) boa.c $(LDFLAGS) -o $@

.PHONY: test-parity
test-parity: all
	python3 ../tests/archive_parity.py
