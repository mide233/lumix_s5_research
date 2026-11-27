# luminol/mod/Makefile — Builds loadable SD modules (output/luminol/LUMINOL.BIN).
CC      := arm-none-eabi-gcc
OBJCOPY := arm-none-eabi-objcopy
PYTHON  := python3

CFLAGS  := -mcpu=cortex-a7 -mthumb -Os -Wall -Wextra -Werror \
           -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-stack-protector -nostdlib -nostartfiles -I../include

OUT_DIR := ../../output/luminol
MOD     ?= mod_luminol_menu

.PHONY: all inspect clean

all: $(OUT_DIR)/LUMINOL.BIN

$(OUT_DIR):
	mkdir -p $(OUT_DIR)

$(OUT_DIR)/$(MOD).elf: $(MOD).c ../include/luminol_api.h luminol_mod.ld | $(OUT_DIR)
	$(CC) $(CFLAGS) -T luminol_mod.ld -o $@ $(MOD).c

$(OUT_DIR)/$(MOD).bin: $(OUT_DIR)/$(MOD).elf
	$(OBJCOPY) -O binary $< $@

$(OUT_DIR)/LUMINOL.BIN: $(OUT_DIR)/$(MOD).bin $(OUT_DIR)/$(MOD).elf
	$(PYTHON) ../../tools/mk_luminol.py \
	  --input $(OUT_DIR)/$(MOD).bin \
	  --elf $(OUT_DIR)/$(MOD).elf \
	  --name $(MOD) \
	  --min-ver 0x0200 --max-ver 0x0290 \
	  -o $@

inspect: $(OUT_DIR)/LUMINOL.BIN
	$(PYTHON) ../../tools/mk_luminol.py --inspect $(OUT_DIR)/LUMINOL.BIN

clean:
	rm -rf $(OUT_DIR)/mod_*.elf $(OUT_DIR)/mod_*.bin $(OUT_DIR)/LUMINOL.BIN
