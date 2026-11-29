# luminol/mod/Makefile — Builds loadable SD modules (output/luminol/LUMINOL.BIN).
CC      := arm-none-eabi-gcc
OBJCOPY := arm-none-eabi-objcopy
PYTHON  := python3

CFLAGS  := -mcpu=cortex-a7 -mthumb -Os -Wall -Wextra -Werror \
           -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-stack-protector -nostdlib -nostartfiles -I../include

OUT_DIR := ../../output/luminol
MOD     ?= mod_luminol_menu

MENU_SRCS := mod_luminol_menu.c ui_gfx.c feat_debug_report.c feat_spec_unlock.c feat_sfx.c feat_menu_bg.c feat_lut.c
MENU_HDRS := ../include/luminol_api.h ../include/luminol_cfg.h \
             ui_gfx.h feat_debug_report.h feat_spec_unlock.h feat_sfx.h feat_menu_bg.h feat_lut.h

ifeq ($(MOD),mod_luminol_menu)
MOD_SRCS := $(MENU_SRCS)
MOD_DEPS := $(MENU_SRCS) $(MENU_HDRS) luminol_mod.ld
else
MOD_SRCS := $(MOD).c
MOD_DEPS := $(MOD).c ../include/luminol_api.h luminol_mod.ld
endif

.PHONY: all inspect clean hello

all: $(OUT_DIR)/LUMINOL.BIN

$(OUT_DIR):
	mkdir -p $(OUT_DIR)

$(OUT_DIR)/$(MOD).elf: $(MOD_DEPS) | $(OUT_DIR)
	$(CC) $(CFLAGS) -T luminol_mod.ld -o $@ $(MOD_SRCS)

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

# Phase 2 Gate C uses a small non-menu module.  Keep it separate so building
# it never overwrites the default LUMINOL.BIN.
hello: $(OUT_DIR)/mod_hello.bin

clean:
	rm -rf $(OUT_DIR)/mod_*.elf $(OUT_DIR)/mod_*.bin $(OUT_DIR)/LUMINOL.BIN
