/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr */
#ifndef S3TEX_H
#define S3TEX_H
#include <stdint.h>
/* Texture pool for stream sections (s3tex.c). s3link arms it when a course is resolved; the pool is
 * created at that course's texture Commit. */
void s3tex_arm(void);
int s3tex_section(uint32_t r, const uint8_t *txcl, uint32_t ntx, const uint8_t *lmcl, uint32_t nlm,
                  const int32_t *txpk, const int32_t *lmpk);
void s3tex_patch(uint32_t rec, const uint8_t *src);
/* The linked section went away (s3link unlink_ground): its pool slots are free again. */
void s3tex_unlink(void);
/* Race time for logs: seconds since GO, or -1 before it (s3link.c). */
double s3link_race_time(void);
void (*s3tex_lookup(unsigned int xbox_va))(void);
#endif
