# Halcyon's demo: the first version (1.1) as a program for the HOME Menu.
#   make DEVKITPRO=/opt/devkitpro MAKEROM=makerom BANNERTOOL=bannertool     -> build/halcyon-app-demo.cia
# It needs devkitARM with libctru (devkitPro's 3ds-dev), makerom, bannertool and Python 3.
DEVKITPRO  ?= /opt/devkitpro
MAKEROM    ?= makerom
BANNERTOOL ?= bannertool
BIN  := $(DEVKITPRO)/devkitARM/bin/arm-none-eabi-
ARCH := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CF   := -O2 -Wall -Wno-misleading-indentation -Wno-parentheses -mword-relocations -ffunction-sections -funsigned-char -fno-builtin -fno-strict-aliasing -std=gnu17 $(ARCH) -D__3DS__ -Isrc -I$(DEVKITPRO)/libctru/include
O    := $(patsubst src/%.c,build/%.o,$(wildcard src/*.c)) build/font_data.o build/hsys.bin.o
all: build/halcyon-app-demo.cia
build/%.o: src/%.c $(wildcard src/*.h)
	@mkdir -p build
	$(BIN)gcc $(CF) -c -o $@ $<
build/%.o: build/%.c
	$(BIN)gcc $(CF) -c -o $@ $<
build/font_data.c: tools/font.txt tools/genfont.py
	@mkdir -p build
	python3 tools/genfont.py $< $@
build/hsys.bin.c: $(wildcard system/*) tools/mkromfs.py
	@mkdir -p build
	python3 tools/mkromfs.py system build/hsys.bin
build/halcyon.elf: $(O)
	PATH=$(DEVKITPRO)/devkitARM/bin:$$PATH $(BIN)gcc -specs=3dsx.specs $(ARCH) -Wl,--gc-sections -o $@ $^ -L$(DEVKITPRO)/libctru/lib -lctru -lm
	$(BIN)strip $@
build/halcyon.smdh: art/icon.png
	$(BANNERTOOL) makesmdh -s "Halcyon" -l "Halcyon (demo)" -p "Halcyon" -i $< -f visible,nosavebackups -o $@
build/halcyon.bnr: art/banner.png art/banner.wav
	$(BANNERTOOL) makebanner -i art/banner.png -a art/banner.wav -o $@
build/halcyon-app-demo.cia: build/halcyon.elf build/halcyon.smdh build/halcyon.bnr demo.rsf
	$(MAKEROM) -f cia -target t -exefslogo -o $@ -elf build/halcyon.elf -rsf demo.rsf -icon build/halcyon.smdh -banner build/halcyon.bnr -ver 5
	$(MAKEROM) -f cxi -target t -exefslogo -o build/halcyon.cxi -elf build/halcyon.elf -rsf demo.rsf -icon build/halcyon.smdh -banner build/halcyon.bnr
clean:
	rm -rf build
.PHONY: all clean
