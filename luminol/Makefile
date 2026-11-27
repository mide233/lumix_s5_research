# Luminol build system (ARMv7-A Cortex-A7 Thumb-2, freestanding)
CC      := arm-none-eabi-gcc
OBJCOPY := arm-none-eabi-objcopy
OBJDUMP := arm-none-eabi-objdump
PYTHON  := python3

CFLAGS  := -mcpu=cortex-a7 -mthumb -Os -Wall -Wextra -Werror \
           -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-stack-protector -nostdlib -nostartfiles -I.

OUT_DIR := ../output/luminol

.PHONY: all clean inspect

all: $(OUT_DIR)/luminol_stub.bin $(OUT_DIR)/LUMINOL.BIN $(OUT_DIR)/luminol_ram_dryrun.bin

$(OUT_DIR):
	mkdir -p $(OUT_DIR)

$(OUT_DIR)/luminol_stub.elf: luminol_stub.c luminol_api.h luminol_stub.ld | $(OUT_DIR)
	$(CC) $(CFLAGS) -T luminol_stub.ld -o $@ luminol_stub.c

$(OUT_DIR)/luminol_stub.bin: $(OUT_DIR)/luminol_stub.elf
	$(OBJCOPY) -O binary $< $@
	@$(PYTHON) -c "import os, subprocess; sz=os.path.getsize('$@'); \
	  assert sz <= 4096, f'Stub too big: {sz}'; \
	  secs = subprocess.check_output(['arm-none-eabi-size', '$<'], text=True); \
	  print(secs.strip()); print(f'luminol_stub.bin: {sz} bytes (OK <= 4096)')"

$(OUT_DIR)/mod_hello.elf: mod_hello.c luminol_api.h luminol_mod.ld | $(OUT_DIR)
	$(CC) $(CFLAGS) -T luminol_mod.ld -o $@ mod_hello.c

$(OUT_DIR)/mod_hello.bin: $(OUT_DIR)/mod_hello.elf
	$(OBJCOPY) -O binary $< $@

$(OUT_DIR)/LUMINOL.BIN: $(OUT_DIR)/mod_hello.bin $(OUT_DIR)/mod_hello.elf
	$(PYTHON) ../tools/mk_luminol.py \
	  --input $(OUT_DIR)/mod_hello.bin \
	  --elf $(OUT_DIR)/mod_hello.elf \
	  --name luminol_hello \
	  --min-ver 0x0270 --max-ver 0x0290 \
	  -o $@

$(OUT_DIR)/luminol_ram_dryrun.elf: luminol_ram_dryrun.c luminol_api.h luminol_ram_dryrun.ld | $(OUT_DIR)
	$(CC) $(CFLAGS) -T luminol_ram_dryrun.ld -o $@ luminol_ram_dryrun.c

$(OUT_DIR)/luminol_ram_dryrun.bin: $(OUT_DIR)/luminol_ram_dryrun.elf
	$(OBJCOPY) -O binary $< $@

inspect: $(OUT_DIR)/LUMINOL.BIN
	$(PYTHON) ../tools/mk_luminol.py --inspect $(OUT_DIR)/LUMINOL.BIN

clean:
	rm -rf $(OUT_DIR)/luminol_stub.* $(OUT_DIR)/mod_hello.* $(OUT_DIR)/luminol_ram_dryrun.* $(OUT_DIR)/LUMINOL.BIN
