# The app edition: Halcyon as a program of the 3DS's own system (a .cia, for the HOME Menu). A demo.
#   make app DEVKITPRO=/opt/devkitpro MAKEROM=makerom BANNERTOOL=bannertool
# It needs devkitARM with libctru (devkitPro's 3ds-dev), makerom and bannertool.
DEVKITPRO  ?= /opt/devkitpro
MAKEROM    ?= makerom
BANNERTOOL ?= bannertool
ACC   := $(DEVKITPRO)/devkitARM/bin/arm-none-eabi-gcc
A     := $(B)/app
AARCH := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
ACF   := -O2 -Wall -Wno-misleading-indentation -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable -mword-relocations -ffunction-sections -fdata-sections -funsigned-char -fno-builtin -fno-strict-aliasing \
         -Wno-parentheses -std=gnu17 $(AARCH) -D__3DS__ -DHALCYON_APP -Isrc/common -I$(DEVKITPRO)/libctru/include
ASRC  := $(filter-out src/common/fat.c src/common/webjs.c src/common/hjs.c src/common/hstore.c src/common/hpiano.c,$(COMMON)) $(B)/font_data.c $(A)/hsys/hsysapp.bin.c src/app/appmain.c src/app/sd.c src/app/netsys.c src/app/nojs.c
AOBJ  := $(patsubst %.c,$(A)/%.o,$(notdir $(ASRC)))
vpath %.c src/app
$(A)/%.o: %.c $(wildcard src/common/*.h) src/app/ctr.h | $(B)
	@mkdir -p $(A)
	$(ACC) $(ACF) -c -o $@ $<
$(A)/hsys/hsysapp.bin.c: $(wildcard system/*) src/app/help.py tools/mkromfs.py | $(B)
	@mkdir -p $(A)/hsys && rm -rf $(A)/hsysdir
	python3 src/app/help.py system $(A)/hsysdir
	python3 tools/mkromfs.py $(A)/hsysdir $(A)/hsys/hsysapp.bin
vpath hsysapp.bin.c $(A)/hsys
$(A)/halcyon.elf: $(AOBJ)
	PATH=$(DEVKITPRO)/devkitARM/bin:$$PATH $(ACC) -specs=3dsx.specs $(AARCH) -Wl,--gc-sections -Wl,--wrap=__system_allocateHeaps -Wl,-Map,$(A)/halcyon.map -o $@ $^ -L$(DEVKITPRO)/libctru/lib -lctru -lm
$(A)/halcyon.smdh: src/app/art/icon.png
	$(BANNERTOOL) makesmdh -s "Halcyon" -l "Halcyon (app edition, demo)" -p "Halcyon" -i $< -f visible,nosavebackups,new3ds -o $@
$(A)/halcyon.bnr: src/app/art/banner.png src/app/art/banner.wav
	$(BANNERTOOL) makebanner -i src/app/art/banner.png -a src/app/art/banner.wav -o $@
$(B)/halcyon-app-demo.cia: $(A)/halcyon.elf $(A)/halcyon.smdh $(A)/halcyon.bnr src/app/app.rsf
	$(DEVKITPRO)/devkitARM/bin/arm-none-eabi-strip -o $(A)/s.elf $<
	$(MAKEROM) -f cia -target t -exefslogo -o $@ -elf $(A)/s.elf -rsf src/app/app.rsf -icon $(A)/halcyon.smdh -banner $(A)/halcyon.bnr -ver 4
	$(MAKEROM) -f cxi -target t -exefslogo -o $(A)/halcyon.cxi -elf $(A)/s.elf -rsf src/app/app.rsf -icon $(A)/halcyon.smdh -banner $(A)/halcyon.bnr
app: $(B)/halcyon-app-demo.cia
.PHONY: app
