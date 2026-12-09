/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - util.h */
#ifndef EVERN_UTIL_H
#define EVERN_UTIL_H

#define LEN(a) (sizeof(a) / sizeof((a)[0]))

void die(const char *fmt, ...);
void warn(const char *fmt, ...);
void childprep(void);
void spawn_sh(const char *cmd);
int clampi(int v, int lo, int hi);

#endif
