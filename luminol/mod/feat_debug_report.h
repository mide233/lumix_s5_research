/* feat_debug_report.h — Feature #4: on-camera diagnostics report + SD export.
 *
 * Replaces the old 8 MiB scratch-memory heatmap.  That scan answered a
 * developer question ("where is the pool fragmented") that a user reporting a
 * bug can neither read nor act on.  What actually helps is a page that states,
 * in one place, everything we ask for when something goes wrong: module/build
 * identity, config state, which hooks are live, feature status, SFX allocations
 * and the re-entry telemetry — plus one button that writes it to
 * a:\LUMINOL\REPORT.TXT so it can be attached to a bug report.
 */
#ifndef LUMINOL_FEAT_DEBUG_REPORT_H
#define LUMINOL_FEAT_DEBUG_REPORT_H

#include <stdint.h>
#include "luminol_api.h"
#include "luminol_cfg.h"

/* Interactive diagnostics page; SET exports to \LUMINOL\REPORT.TXT. */
void feat_debug_report_ui(const luminol_ctx_t *ctx, const luminol_cfg_t *cfg);

/* Fill `lines` with the report text (one string per line).  Returns the number
 * of lines used.  Exposed for tests and for the SD exporter. */
uint32_t feat_debug_report_build(const luminol_ctx_t *ctx,
                                 const luminol_cfg_t *cfg,
                                 char (*lines)[112], uint32_t max_lines);

#endif /* LUMINOL_FEAT_DEBUG_REPORT_H */
