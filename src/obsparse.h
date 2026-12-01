/* Astrographia — reading astrometric reports (MPC 80 columns, ADES PSV) for the orbit fit.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_OBSPARSE_H
#define AG_OBSPARSE_H

#include "../core/orbit.h"
#include "report.h"

/* Readable designation from the 12 packed characters of the 80-column format:
 * "00596       " -> "596", "     K10A12B" -> "2010 AB12", "0001P       " -> "1P", "    CJ95O010" -> "C/1995 O1". */
void mpc_unpack(const char *cols12, char *out, size_t len);

/* Appends the observations of a file (80 columns or ADES PSV, told apart by their content).
 * Satellite, radar and roving lines are skipped and counted in *skipped. Returns how many were added, -1 on error. */
int  obs_read_file(const char *path, Obs **o, int *n, int *cap, int *skipped, char *err, size_t errlen);

/* Observations from the measurements of the session. */
int  obs_from_meas(const Meas *m, int nm, const char *code, Obs **o, int *n, int *cap);

/* Distinct designations, in order of appearance (the caller frees the array, not the strings it points into). */
int  obs_objects(const Obs *o, int n, const char ***names);

/* The MPC list of observatory codes, in ~/.local/share/astrographia/ObsCodes.html; downloaded with curl or wget
 * when asked (download = 1) or missing. Returns how many sites it has, -1 if none. */
int  obscodes_load(SiteList *l, int download, char *err, size_t errlen);
const char *obscodes_path(void);

/* The observatory of the configuration (own code, coordinates); 0 if its coordinates are not set. */
int  site_from_config(const Config *c, Site *s);

#endif
