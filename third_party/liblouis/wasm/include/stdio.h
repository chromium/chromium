// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_LIBLOUIS_WASM_INCLUDE_STDIO_H_
#define THIRD_PARTY_LIBLOUIS_WASM_INCLUDE_STDIO_H_

#include <stdarg.h>
#include <stddef.h>

#define EOF (-1)

typedef struct FILE FILE;

extern FILE *stderr;
extern FILE *stdout;

FILE *fopen(const char *pathname, const char *mode);
int fclose(FILE *stream);
int fgetc(FILE *stream);
int fputc(int c, FILE *stream);
int fflush(FILE *stream);

int sprintf(char *str, const char *format, ...);
int snprintf(char *str, size_t size, const char *format, ...);
int vsnprintf(char *str, size_t size, const char *format, va_list ap);
int fprintf(FILE *stream, const char *format, ...);
int vfprintf(FILE *stream, const char *format, va_list ap);
int printf(const char *format, ...);
int puts(const char *s);

#endif  // THIRD_PARTY_LIBLOUIS_WASM_INCLUDE_STDIO_H_
