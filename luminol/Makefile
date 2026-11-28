# Top-level Luminol Makefile
#   luminol/firmware/ : Resident green-zone stub, RAM dry-run trigger, UPD builder
#   luminol/mod/      : Loadable SD card modules (LUMINOL.BIN)
#   luminol/include/  : Shared public ABI (luminol_api.h)

.PHONY: all firmware mod hello upd inspect clean

all: firmware mod hello

firmware:
	$(MAKE) -C firmware all

mod:
	$(MAKE) -C mod all

hello:
	$(MAKE) -C mod MOD=mod_hello hello

upd:
	$(MAKE) -C firmware upd

inspect:
	$(MAKE) -C mod inspect

clean:
	$(MAKE) -C firmware clean
	$(MAKE) -C mod clean
