# Top-level Luminol Makefile
#   luminol/firmware/ : Resident green-zone stub, RAM dry-run trigger, UPD builder
#   luminol/mod/      : Loadable SD card modules (LUMINOL.BIN)
#   luminol/include/  : Shared public ABI (luminol_api.h)

.PHONY: all firmware mod upd inspect clean

all: firmware mod

firmware:
	$(MAKE) -C firmware all

mod:
	$(MAKE) -C mod all

upd:
	$(MAKE) -C firmware upd

inspect:
	$(MAKE) -C mod inspect

clean:
	$(MAKE) -C firmware clean
	$(MAKE) -C mod clean
