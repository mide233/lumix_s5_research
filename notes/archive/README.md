# `notes/archive/` — Historical Experiment Logs, Audits & Point-in-Time Handoffs

This directory preserves the original 2026-11-28/29 investigation logs, experiment transcripts, closed audits, and point-in-time handoffs so raw disassembly, test logs, and negative results are never lost while keeping `notes/` concise and non-redundant.

| Archived File | Nature | Where Active Conclusions Live |
|---|---|---|
| `EXP01_06320000_CONSUMERS.md` | Dynamic/static ownership probe of `0x06320000..0x06350400` (`eep_act` + `history`) | `notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md`, `notes/PROGRAM_RAM_IMAGE_DELTA.md` |
| `EXP02_PAGE_COMPOSITOR_FB.md` | Page compositor & `surf+0x0E` target FB discovery | `notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md`, `notes/LUMINOL_STABILITY_PLAYBOOK.md` |
| `EXP02B_MENU_PREDICATE_HOOK.md` | Wallpaper menu predicate + post-`vgFinish` blend verification | `luminol/mod/feat_menu_bg.c`, `notes/LUMINOL_STABILITY_PLAYBOOK.md` |
| `EXP03_AUDIO_POOL_MAP.md` | 8 MiB pool `0x8F000000` audio/SFX ownership probe | `notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md`, `notes/LUMINOL_STABILITY_PLAYBOOK.md` |
| `EXP04_SDHCI_MEDIA_TIMEOUT.md` | Static analysis of QEMU 100 s `0x067B0064` media timeout | `luminol/mod/mod_luminol_menu.c`, `notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md` |
| `EXP04B_SDHCI_PROBE.md` | Dynamic SDHI/media-event probe & private QEMU stub validation | `notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md` |
| `EXP_FOLLOWUPS_2026-11-29.md` | Follow-ups on `eep_act`, `0x068324CB`, `0x06809784` direction, postboot header | `notes/OFFICIAL_SETTINGS_PERSISTENCE.md`, `notes/NAND_CONTROLLER_AND_LAYOUT.md` |
| `REAL_HW_SAVE_EXIT_INVESTIGATION.md` | Real-hardware Save & Exit reboot/freeze root-cause investigation | `notes/OFFICIAL_SETTINGS_PERSISTENCE.md`, `notes/REAL_HARDWARE_TEST_PLAN.md` |
| `LUMINOL_DOCS_AUDIT_2026-11-29.md` | Point-in-time 37-item doc audit of `1d6a67e` (all 13 high-risk items closed) | Applied across `HANDOFF.md`, `notes/INDEX.md`, `notes/LUMINOL_*.md` |
| `LUMINOL_DEV_INFRA_AUDIT.md` | Point-in-time test infrastructure audit & layered workflow design | `notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md`, `tools/README.md` |
| `LUMINOL_LESSONS_LEARNED.md` | Phase 5–6 debugging lessons, timeboxes & antipattern retrospective | `notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md`, `notes/LUMINOL_STABILITY_PLAYBOOK.md` |
| `LUMINOL_PHASE6_HANDOFF.md` | Point-in-time Phase 6 `1d6a67e` handoff | `HANDOFF.md`, `notes/LUMINOL_PHASE6_LUT_PLAN.md` |
| `HANDOFF_2026-11-29_NEXT_AGENT.md` | Point-in-time `8535772` handoff to next agent | `HANDOFF.md` |
| `HANDOFF_FULL_2026-11-29.md` | Verbatim 32 KB `HANDOFF.md` before the 2026-11-29 slimming (QEMU/HW facts moved to `notes/QEMU_HW_MODEL_FACTS.md`) | `HANDOFF.md`, `notes/QEMU_HW_MODEL_FACTS.md` |
