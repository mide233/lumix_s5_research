# Lumix DC-S5 Firmware Research & QEMU pvc03v Makefile
#
# Official production firmware / DevKit / plugin builds live in:
#   playground/Luminol  (https://github.com/LumiMod/Luminol)
#
# This Makefile covers research-repo integrity, documentation verification,
# and full-system QEMU pvc03v build/smoke checks.

PYTHON ?= python3

.PHONY: help doctor doctor-json check docs-check qemu-build qemu-smoke test-svc lab-setup clean-runs

help:
	@echo "Lumix DC-S5 Research & QEMU pvc03v targets:"
	@echo "  make doctor       static health check (pvc03v parity, core dumps, docs, git hygiene)"
	@echo "  make doctor-json  machine-readable JSON health report"
	@echo "  make docs-check   verify active doc links & notes/INDEX.md coverage"
	@echo "  make qemu-build   build tools_re/qemu-build/qemu-system-arm (pvc03v)"
	@echo "  make qemu-smoke   45s full-chain pvc03v UI boot smoke test"
	@echo "  make test-svc     QEMU PVC03V_SVC=1 out-of-band service channel self-test"
	@echo "  make lab-setup    install JADX & decompile LUMIX Lab Android APK into output/lumix_lab/"
	@echo "  make clean-runs   remove temporary /tmp/s5_* & /tmp/luminol_* scratch runs"

doctor:
	$(PYTHON) tools/research_doctor.py

doctor-json:
	@$(PYTHON) tools/research_doctor.py --json

check: doctor

docs-check:
	$(PYTHON) tools/check_docs.py

qemu-build:
	./qemu/build_qemu.sh

qemu-smoke: doctor
	$(PYTHON) tools/s5_qemu_run.py --tag ui --seconds 45 --env PVC03V_DMP_TRACE=1

test-svc: doctor
	$(PYTHON) tools/s5_svc_selftest.py

lab-setup:
	bash tools_re/setup_lumix_lab_env.sh

clean-runs:
	rm -rf /tmp/luminol_runs /tmp/luminol_failures /tmp/luminol_repro_* /tmp/s5_qemu_*
