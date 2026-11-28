# Luminol / S5 QEMU development entry points.
#
# Layered workflow (details: notes/LUMINOL_DEV_INFRA_AUDIT.md):
#   make module          clean rebuild of the SD module (zero warnings, BSS red line)
#   make doctor          fast static preflight; must PASS before QEMU
#   make repro           minimal hypothesis-specific probe (default P6)
#   make repro PHASE=p5  minimal P5 Save & Exit frame probe
#   make test-qemu       canonical QEMU regression (phase2 -> menu -> phase5 -> phase6)
#   make test-phase6     only the Phase 6 canonical suite
#   make package         resident stub + V2.0 UPD (writes output/luminol/, no flashing)
#
# Prerequisites:
#   module/package : arm-none-eabi-gcc/objcopy/nm/readelf/size
#   doctor         : built module + output/* assets (run make module first)
#   QEMU suites    : tools_re/qemu-build/qemu-system-arm, 132 MiB flash image,
#                    output/decrypted/loader1.bin, Pillow, gdb-multiarch
#
# Timing (rough, warm cache): module <10 s; doctor <2 s; minimal repro ~40-60 s;
# one canonical suite several minutes; full canonical usually tens of minutes.
# Do not use `make test-qemu` as an iteration loop.

PYTHON ?= python3
PHASE  ?= p6

.PHONY: help module mod doctor repro test-qemu test-canonical \
        test-phase2 test-menu test-phase5 test-phase6 package check

help:
	@echo "Luminol / S5 QEMU targets:"
	@echo "  make module          clean rebuild output/luminol/LUMINOL.BIN"
	@echo "  make doctor          static preflight (BSS/cfg/scratch/hooks/flash/assets)"
	@echo "  make repro [PHASE=p6|p5]  minimal hypothesis probe (default iteration)"
	@echo "  make test-qemu       canonical: phase2, menu, phase5, phase6"
	@echo "  make test-phase2     only Phase 2 3-gate suite (UI + OSD + stub)"
	@echo "  make test-menu       only Phase 4 menu suite"
	@echo "  make test-phase5     only Phase 5 suite"
	@echo "  make test-phase6     only Phase 6 LUT suite"
	@echo "  make package         build resident stub + V2.0 UPD package"
	@echo "  make check           alias for doctor (fast local gate)"

module:
	$(MAKE) -C luminol/mod clean all
	$(MAKE) -C luminol/mod MOD=mod_hello hello

# Backwards-compatible short name; same semantics as `make -C luminol/mod`.
mod: module

doctor:
	$(PYTHON) tools/luminol_test_doctor.py

# Minimal repro is the default iteration entry, never a canonical substitute.
repro:
	$(PYTHON) tools/luminol_test_runner.py --suite minimal --phase $(PHASE)

test-qemu:
	$(PYTHON) tools/luminol_test_runner.py --suite canonical

test-canonical: test-qemu

test-phase2:
	$(PYTHON) tools/luminol_test_runner.py --suite phase2

test-menu:
	$(PYTHON) tools/luminol_test_runner.py --suite menu

test-phase5:
	$(PYTHON) tools/luminol_test_runner.py --suite phase5

test-phase6:
	$(PYTHON) tools/luminol_test_runner.py --suite phase6

package:
	$(MAKE) -C luminol/firmware upd

check: doctor
