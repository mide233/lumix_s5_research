# luminol/firmware/Makefile — Builds the resident green-zone Luminol Stub,
# Phase 3 RAM dry-run trigger, and the official-menu Luminol v2.0 UPD package.
CC      := arm-none-eabi-gcc
OBJCOPY := arm-none-eabi-objcopy
PYTHON  := python3

CFLAGS  := -mcpu=cortex-a7 -mthumb -Os -Wall -Wextra -Werror \
           -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-stack-protector -nostdlib -nostartfiles -I../include

OUT_DIR := ../../output/luminol

.PHONY: all upd clean

all: $(OUT_DIR)/luminol_stub.bin $(OUT_DIR)/luminol_ram_dryrun.bin

$(OUT_DIR):
	mkdir -p $(OUT_DIR)

$(OUT_DIR)/luminol_stub.elf: luminol_stub.c ../include/luminol_api.h luminol_stub.ld | $(OUT_DIR)
	$(CC) $(CFLAGS) -T luminol_stub.ld -o $@ luminol_stub.c

$(OUT_DIR)/luminol_stub.bin: $(OUT_DIR)/luminol_stub.elf
	$(OBJCOPY) -O binary $< $@
	@$(PYTHON) -c "import os, subprocess; sz=os.path.getsize('$@'); \
	  assert sz <= 4096, f'Stub too big: {sz}'; \
	  print(subprocess.check_output(['arm-none-eabi-size', '$<'], text=True).strip()); \
	  print(f'luminol_stub.bin: {sz} bytes (OK <= 4096)')"

$(OUT_DIR)/luminol_ram_dryrun.elf: luminol_ram_dryrun.c ../include/luminol_api.h luminol_ram_dryrun.ld | $(OUT_DIR)
	$(CC) $(CFLAGS) -T luminol_ram_dryrun.ld -o $@ luminol_ram_dryrun.c

$(OUT_DIR)/luminol_ram_dryrun.bin: $(OUT_DIR)/luminol_ram_dryrun.elf
	$(OBJCOPY) -O binary $< $@

upd: $(OUT_DIR)/luminol_stub.bin
	$(PYTHON) ../../tools/mk_custom_upd.py \
	  --body-ver 0x0200 --pkg-ver 0x0281 --plan-b \
	  --luminol $(OUT_DIR)/luminol_stub.bin \
	  --menu-text "原神，启动!" \
	  --save-prog $(OUT_DIR)/program_v20_luminol.bin \
	  -o $(OUT_DIR)/S5___V20_luminol.bin

clean:
	rm -rf $(OUT_DIR)/luminol_stub.* $(OUT_DIR)/luminol_ram_dryrun.*
