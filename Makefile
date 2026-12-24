# Halcyon - bare-metal operating environment for the Nintendo 3DS
CROSS   ?= arm-none-eabi-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
B       := build

COMMON  := $(wildcard src/common/*.c)
# mp3.c uses floating point: on the ARM11 it is built for the VFP unit (softfp calling convention)
COMMON_ARM11 := $(filter-out src/common/mp3.c,$(COMMON)) $(B)/mp3_vfp.o
GEN     := $(B)/font_data.c $(B)/hsys.bin.c $(B)/webjs_page.c
# QuickJS (MIT licence), for the scripts of modern pages
QJS     := quickjs dtoa cutils libregexp libunicode
QJS_DEF := -DHALCYON -D_GNU_SOURCE '-DCONFIG_VERSION="halcyon"' -w
# (the two -f: here a uint32_t is a long, and QuickJS among others reads one through an int pointer; without them the compiler
# drops such writes, and a page's script that went through a text letter by letter stopped Halcyon)
CFLAGS_COMMON := -O2 -fno-strict-aliasing -fwrapv -Wall -Wno-misleading-indentation -ffreestanding -fno-builtin -nostdlib \
                 -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-exceptions -Isrc/common
ARM11_CFLAGS := $(CFLAGS_COMMON) -marm -march=armv6k -mtune=mpcore -mfloat-abi=soft -mno-unaligned-access $(EXTRA_CFLAGS)
ARM9_CFLAGS  := $(CFLAGS_COMMON) -marm -march=armv5te -mtune=arm946e-s

ARM9_LOAD  := 0x08000040
ARM11_LOAD := 0x1FF80000

all: halcyon.firm

$(B):
	mkdir -p $(B) $(B)/sim

$(B)/font_data.c: tools/font.txt tools/genfont.py | $(B)
	python3 tools/genfont.py $< $@

$(B)/webjs_page.c: src/js/page.js tools/genjs.py | $(B)
	python3 tools/genjs.py $< $@

system/STARTUP.WAV: tools/mksounds.py
	python3 tools/mksounds.py system

# HALCYON.SYM: the ARM11 program's functions and their addresses, for the blue error screen
$(B)/HALCYON.SYM: $(B)/arm11.elf
	$(CROSS)nm -n --defined-only $< | awk '$$2 ~ /^[tT]$$/ && $$3 !~ /^\$$/ && ($$1 < "2f000000" || $$3 == "page_scripts") { print $$1, substr($$3, 1, 40) }' > $@
$(B)/hsys.bin.c: system/STARTUP.WAV $(wildcard system/*) $(B)/HALCYON.SYM tools/mkromfs.py | $(B)
	rm -rf $(B)/hsysdir && mkdir -p $(B)/hsysdir && cp system/* $(B)/hsysdir/ && cp $(B)/HALCYON.SYM $(B)/hsysdir/
	python3 tools/mkromfs.py $(B)/hsysdir $(B)/hsys.bin

# The system volume (HSYS) is a FIRM section of its own, loaded into FCRAM at HSYS_ADDR
HSYS_ADDR := 0x21000000
# js.c works in doubles: also built for the VFP unit (it stays in the FCRAM code: see link.ld)
$(B)/o11/js.o: src/common/js.c $(wildcard src/common/*.h) | $(B)
	@mkdir -p $(B)/o11
	$(CC) $(subst -mfloat-abi=soft,-mfloat-abi=softfp -mfpu=vfp,$(ARM11_CFLAGS)) -c -o $@ $<
$(B)/o11/css.o: src/common/css.c $(wildcard src/common/*.h) | $(B)
	@mkdir -p $(B)/o11
	$(CC) $(subst -mfloat-abi=soft,-mfloat-abi=softfp -mfpu=vfp,$(ARM11_CFLAGS)) -c -o $@ $<
$(B)/o11/svg.o: src/common/svg.c $(wildcard src/common/*.h) | $(B)
	@mkdir -p $(B)/o11
	$(CC) $(subst -mfloat-abi=soft,-mfloat-abi=softfp -mfpu=vfp,$(ARM11_CFLAGS)) -c -o $@ $<
$(B)/o11/webjs.o: src/common/webjs.c $(wildcard src/common/*.h) third_party/quickjs/quickjs.h | $(B)
	@mkdir -p $(B)/o11
	$(CC) $(subst -mfloat-abi=soft,-mfloat-abi=softfp -mfpu=vfp,$(ARM11_CFLAGS)) -c -o $@ $<
$(B)/o11/hjs.o: src/common/hjs.c $(wildcard src/common/*.h) third_party/quickjs/quickjs.h | $(B)
	@mkdir -p $(B)/o11
	$(CC) $(subst -mfloat-abi=soft,-mfloat-abi=softfp -mfpu=vfp,$(ARM11_CFLAGS)) -c -o $@ $<
$(B)/o11/hpiano.o: src/common/hpiano.c $(wildcard src/common/*.h) | $(B)
	@mkdir -p $(B)/o11
	$(CC) $(subst -mfloat-abi=soft,-mfloat-abi=softfp -mfpu=vfp,$(ARM11_CFLAGS)) -c -o $@ $<
$(B)/o11/jlibc.o: src/arm11/jlibc.c src/common/bsod.h | $(B)
	@mkdir -p $(B)/o11
	$(CC) $(subst -mfloat-abi=soft,-mfloat-abi=softfp -mfpu=vfp,$(ARM11_CFLAGS)) -c -o $@ $<
$(B)/qjs/%.o: third_party/quickjs/%.c $(wildcard third_party/quickjs/*.h) | $(B)
	@mkdir -p $(B)/qjs
	$(CC) $(subst -Wall -Wno-misleading-indentation,,$(subst -fno-builtin,,$(subst -mfloat-abi=soft,-mfloat-abi=softfp -mfpu=vfp,$(ARM11_CFLAGS)))) $(QJS_DEF) '-DPRId64="lld"' '-DPRIu64="llu"' -c -o $@ $<
$(B)/o11/aac.o: src/common/aac.c $(wildcard src/common/*.h) | $(B)
	@mkdir -p $(B)/o11
	$(CC) $(subst -mfloat-abi=soft,-mfloat-abi=softfp -mfpu=vfp,$(ARM11_CFLAGS)) -c -o $@ $<
$(B)/o11/dsp.o: src/common/dsp.c $(wildcard src/common/*.h) | $(B)
	@mkdir -p $(B)/o11
	$(CC) $(subst -mfloat-abi=soft,-mfloat-abi=softfp -mfpu=vfp,$(ARM11_CFLAGS)) -c -o $@ $<
$(B)/mp3_vfp.o: src/common/mp3.c src/common/mp3.h src/common/minimp3.h | $(B)
	$(CC) $(subst -mfloat-abi=soft,-mfloat-abi=softfp -mfpu=vfp,$(ARM11_CFLAGS)) -c -o $@ src/common/mp3.c
# ARM11: one object per source file, so the linker can place whole files. Code and constants
# of the files in FCODE_FILES go to a second FIRM section in FCRAM (FCODE_ADDR); the rest stays in
# the 432 KB of AXI WRAM (the hot paths: graphics, video and sound decoding, Wi-Fi, TCP/TLS).
FCODE_ADDR := 0x21100000
ARM11_SRC := src/arm11/main.c src/arm11/codec.c src/arm11/wifi.c src/arm11/sdmmc.c src/arm11/camera.c $(filter-out src/common/mp3.c,$(COMMON)) $(B)/font_data.c $(B)/webjs_page.c src/arm11/jlibc.c
ARM11_OBJ := $(B)/o11/start.o $(patsubst %.c,$(B)/o11/%.o,$(notdir $(ARM11_SRC))) $(B)/mp3_vfp.o $(patsubst %,$(B)/qjs/%.o,$(QJS))
vpath %.c src/arm11 src/common $(B)
$(B)/o11/%.o: %.c $(wildcard src/common/*.h) src/arm11/codec.h src/arm11/wifi.h | $(B)
	@mkdir -p $(B)/o11
	$(CC) $(ARM11_CFLAGS) -DHSYS_ADDR=$(HSYS_ADDR) -c -o $@ $<
# programs that never wait on the processor are built small: .fcode has 1 MB
$(patsubst %,$(B)/o11/%.o,update books chat weather news help abacus clocktools calendar mail radio themes wiki maps js sites): ARM11_CFLAGS += -Os
$(B)/o11/start.o: src/arm11/start.s $(B)/arm9.bin | $(B)
	@mkdir -p $(B)/o11
	$(CC) $(ARM11_CFLAGS) -c -o $@ $<
$(B)/arm11.elf: $(ARM11_OBJ) src/arm11/link.ld
	$(CC) $(ARM11_CFLAGS) -T src/arm11/link.ld -o $@ $(ARM11_OBJ) $(shell $(CC) -marm -march=armv6k -mfloat-abi=softfp -mfpu=vfp -print-file-name=libm.a) -lgcc
$(B)/arm11.bin: $(B)/arm11.elf
	$(OBJCOPY) -O binary -j .text -j .rodata -j .data $< $@
$(B)/fcode.bin: $(B)/arm11.elf
	$(OBJCOPY) -O binary -j .fcode -j .jcode $< $@

$(B)/arm9.elf: src/arm9/start.s src/arm9/link.ld | $(B)
	$(CC) $(ARM9_CFLAGS) -T src/arm9/link.ld -o $@ src/arm9/start.s

$(B)/arm9.bin: $(B)/arm9.elf
	$(OBJCOPY) -O binary -j .text -j .rodata -j .data $< $@

halcyon.firm: $(B)/arm9.bin $(B)/arm11.bin $(B)/fcode.bin $(B)/hsys.bin.c tools/mkfirm.py
	python3 tools/mkfirm.py $@ --arm9 $(B)/arm9.bin $(ARM9_LOAD) --arm11 $(B)/arm11.bin $(ARM11_LOAD) --data $(B)/hsys.bin $(HSYS_ADDR) --data $(B)/fcode.bin $(FCODE_ADDR)

# Host simulator: renders scripted sessions to PPM screenshots
sim: $(B)/sim/sim
$(B)/sim/qjs_%.o: third_party/quickjs/%.c | $(B)
	gcc -O2 $(QJS_DEF) -c -o $@ $<
$(B)/sim/sim: sim/sim.c $(COMMON) $(GEN) $(patsubst %,$(B)/sim/qjs_%.o,$(QJS))
	gcc -O2 -funsigned-char -Wall -Wno-misleading-indentation -fno-builtin -Isrc/common -o $@ sim/sim.c $(COMMON) $(GEN) $(patsubst %,$(B)/sim/qjs_%.o,$(QJS)) -lm

clean:
	rm -rf $(B) halcyon.firm

.PHONY: all sim clean

-include src/app/app.mk
