# Luminol / DC-S5 QEMU development entry points.
#
# Layered workflow (details: notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md):
#   make module            clean rebuild LUMINOL.BIN + mod_hello.bin (-Werror + BSS assert)
#   make doctor            29-check static preflight; must PASS before QEMU
#   make repro             minimal hypothesis probe (default p6; PHASE=p5 for Save & Exit)
#   make test-wallpaper    wallpaper decoder: JPEG 4:2:0/4:2:2/4:4:4/gray + BMP + rejects
#   make test-commit-lite  512 B eep_ow commit-lite vs RAM ONLY NAND trace proof
#   make test-phase5       Phase 5 canonical (4 features + 6/6 wallpaper hook restore)
#   make test-phase6       Phase 6 canonical (3D LUT direct output + sentinels)
#   make test-menu         Phase 4 canonical (Control Center FDL UI + eep_ow)
#   make test-phase2       Phase 2 canonical (red-zone + 7-case stub + UI/OSD)
#   make test-qemu         full canonical: phase2 -> commit-lite -> menu -> phase5 -> phase6
#   make docs-check        doc links / orphan notes / START_HERE facts (also in doctor)
#   make package           resident stub + V2.0 UPD (writes output/luminol/, no flashing)

PYTHON ?= python3
PHASE  ?= p6

.PHONY: help module mod doctor doctor-json repro ports clean-runs \
        test-qemu test-canonical test-phase2 test-commit-lite test-wallpaper \
        test-menu test-phase5 test-phase6 package check docs-check

help:
	@echo "Luminol / DC-S5 development targets:"
	@echo "  make module             clean rebuild LUMINOL.BIN + mod_hello.bin"
	@echo "  make doctor             29-check static preflight gate (<2 s)"
	@echo "  make doctor-json        machine-readable JSON preflight report"
	@echo "  make repro [PHASE=p6|p5] minimal hypothesis probe (default iteration)"
	@echo "  make test-commit-lite   512 B commit-lite vs RAM ONLY NAND proof"
	@echo "  make test-wallpaper     wallpaper decoder (JPEG sampling variants + BMP)"
	@echo "  make test-phase2        Phase 2 3-gate canonical (UI + OSD + stub)"
	@echo "  make test-menu          Phase 4 Control Center + eep_ow canonical"
	@echo "  make test-phase5        Phase 5 4-feature + hook restore canonical"
	@echo "  make test-phase6        Phase 6 3D LUT canonical"
	@echo "  make test-qemu          full canonical (all 5 suites, stop on first fail)"
	@echo "  make docs-check         doc links, orphan notes, START_HERE facts"
	@echo "  make ports              print central QMP/SVC/GDB port map"
	@echo "  make package            build resident stub + V2.0 UPD (after doctor)"
	@echo "  make clean-runs         remove /tmp/luminol_runs and /tmp/luminol_failures"

module:
	$(MAKE) -C luminol/mod clean all
	$(MAKE) -C luminol/mod MOD=mod_hello hello

mod: module

doctor:
	$(PYTHON) tools/luminol_test_doctor.py

doctor-json:
	@$(PYTHON) tools/luminol_test_doctor.py --json

check: doctor

docs-check:
	$(PYTHON) tools/check_docs.py

ports:
	$(PYTHON) tools/luminol_test_runner.py --print-ports

repro:
	$(PYTHON) tools/luminol_test_runner.py --suite minimal --phase $(PHASE)

test-qemu:
	$(PYTHON) tools/luminol_test_runner.py --suite canonical

test-canonical: test-qemu

test-phase2:
	$(PYTHON) tools/luminol_test_runner.py --suite phase2

test-commit-lite:
	$(PYTHON) tools/luminol_test_runner.py --suite commit-lite

test-wallpaper:
	$(PYTHON) tools/luminol_test_runner.py --suite wallpaper

test-menu:
	$(PYTHON) tools/luminol_test_runner.py --suite menu

test-phase5:
	$(PYTHON) tools/luminol_test_runner.py --suite phase5

test-phase6:
	$(PYTHON) tools/luminol_test_runner.py --suite phase6

package: doctor
	$(MAKE) -C luminol/firmware upd

clean-runs:
	rm -rf /tmp/luminol_runs /tmp/luminol_failures /tmp/luminol_repro_*
