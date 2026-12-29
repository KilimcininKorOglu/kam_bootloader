# The libraries in third_party, included by the Makefile. The warnings of
# foreign code are off, and zstd takes its small decoders: a kernel is a few
# megabytes, the BIOS path has little room.
THIRD_MODULES := zstddeclib inflate inftrees inffast adler32 zutil \
                 aes_ct64 aes_ct64_dec aes_ct64_enc sha1 sha2small sha2big \
                 hmac dec32le enc32le dec32be enc32be dec64be enc64be \
                 monocypher layouts
# BearSSL: only code that every processor runs, no random numbers and no clock.
BEAR_FLAGS := -Ithird_party/bearssl -DBR_64=1 -DBR_AES_X86NI=0 -DBR_SSE2=0 \
              -DBR_RDRAND=0 -DBR_USE_URANDOM=0 -DBR_USE_WIN32_RAND=0 \
              -DBR_USE_UNIX_TIME=0 -DBR_USE_WIN32_TIME=0
THIRD_FLAGS := -w -Ithird_party/shim -DZ_SOLO -DNO_GZIP \
               -DZSTD_STRIP_ERROR_STRINGS -DZSTD_NO_INTRINSICS \
               -DZSTD_NO_INLINE -DDYNAMIC_BMI2=0 -DHUF_FORCE_DECOMPRESS_X1 \
               -DZSTD_FORCE_DECOMPRESS_SEQUENCES_SHORT $(BEAR_FLAGS)
# What src/core/unpack.c and crypt.c need to see their headers.
THIRD_INC := -Ithird_party/zstd -Ithird_party/zlib -DZ_SOLO $(BEAR_FLAGS) \
             -Ithird_party/monocypher -Ithird_party/xkeyboard-config
THIRD_HEADERS := $(wildcard third_party/*/*.h)

vpath %.c third_party/zstd third_party/zlib third_party/bearssl \
  third_party/monocypher third_party/xkeyboard-config

# The Windows target makes zstd look for the functions of Microsoft's compiler.
THIRD_X64 := $(THIRD_MODULES:%=$(BUILD)/third_x64/%.o)
$(BUILD)/third_x64/%.o: %.c $(THIRD_HEADERS) third_party.mk
	@mkdir -p $(@D)
	$(CC_X64) $(CFLAGS) -Os $(THIRD_FLAGS) -U_MSC_VER $< -o $@

THIRD_AA64 := $(THIRD_MODULES:%=$(BUILD)/third_aa64/%.o)
$(BUILD)/third_aa64/%.o: %.c $(THIRD_HEADERS) third_party.mk
	@mkdir -p $(@D)
	$(CC_AA64) $(CFLAGS) -Os $(THIRD_FLAGS) -U_MSC_VER $< -o $@

THIRD_BIOS := $(THIRD_MODULES:%=$(BUILD)/third_bios/%.o)
$(BUILD)/third_bios/%.o: %.c $(THIRD_HEADERS) third_party.mk
	@mkdir -p $(@D)
	$(CC_BIOS) $(BCFLAGS) -fpie $(THIRD_FLAGS) $< -o $@

# For the tests on the host.
THIRD_HOST := $(THIRD_MODULES:%=$(BUILD)/third_host/%.o)
$(BUILD)/third_host/%.o: %.c $(THIRD_HEADERS) third_party.mk
	@mkdir -p $(@D)
	cc -O1 -g -fsanitize=address $(THIRD_FLAGS) -c $< -o $@

$(BUILD)/keymap_x64.o $(BUILD)/keymap_aa64.o: \
  CFLAGS += -Ithird_party/xkeyboard-config
$(BUILD)/keymap_bios.o: BCFLAGS += -Ithird_party/xkeyboard-config
$(BUILD)/unpack_x64.o $(BUILD)/unpack_aa64.o: CFLAGS += $(THIRD_INC)
$(BUILD)/unpack_bios.o: BCFLAGS += $(THIRD_INC)
$(BUILD)/crypt_x64.o $(BUILD)/crypt_aa64.o: \
  CFLAGS += $(THIRD_INC) -Ithird_party/shim -Wno-unused-parameter
$(BUILD)/crypt_bios.o: \
  BCFLAGS += $(THIRD_INC) -Ithird_party/shim -Wno-unused-parameter
