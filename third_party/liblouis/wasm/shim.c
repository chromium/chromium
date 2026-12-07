// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include "include/stdio.h"
#include "include/sys/stat.h"

// --- Heap Allocator (sbrk + boundary-tag allocator) ---

extern char __heap_base;
static uintptr_t s_brk = 0;

void *sbrk(intptr_t inc) {
  if (!s_brk) {
    s_brk = ((uintptr_t)&__heap_base + 7) & ~(uintptr_t)7;
  }
  uintptr_t old = s_brk;
  if (inc > 0) {
    uint64_t next_64 = (uint64_t)s_brk + (uint64_t)inc;
    if (next_64 > 0xFFFFFFFFULL) {
      return (void *)-1;
    }
    uintptr_t next = (uintptr_t)next_64;
    size_t cur_pages = __builtin_wasm_memory_size(0);
    size_t need_pages = (size_t)((next_64 + 65535) / 65536);
    if (need_pages > cur_pages) {
      if (__builtin_wasm_memory_grow(0, need_pages - cur_pages) == (size_t)-1) {
        return (void *)-1;
      }
    }
    s_brk = next;
  }
  return (void *)old;
}

// Loop-based memory primitives to avoid recursive compiler intrinsic lowering.
void *memset(void *dst, int val, size_t n) {
  unsigned char *d = (unsigned char *)dst;
  while (n--) {
    *d++ = (unsigned char)val;
  }
  return dst;
}

void *memcpy(void *dst, const void *src, size_t n) {
  unsigned char *d = (unsigned char *)dst;
  const unsigned char *s = (const unsigned char *)src;
  while (n--) {
    *d++ = *s++;
  }
  return dst;
}

void *memmove(void *dst, const void *src, size_t n) {
  unsigned char *d = (unsigned char *)dst;
  const unsigned char *s = (const unsigned char *)src;
  if (d < s) {
    while (n--) {
      *d++ = *s++;
    }
  } else if (d > s) {
    d += n;
    s += n;
    while (n--) {
      *--d = *--s;
    }
  }
  return dst;
}

int memcmp(const void *s1, const void *s2, size_t n) {
  const unsigned char *p1 = (const unsigned char *)s1;
  const unsigned char *p2 = (const unsigned char *)s2;
  while (n--) {
    if (*p1 != *p2) {
      return *p1 - *p2;
    }
    p1++;
    p2++;
  }
  return 0;
}

// Boundary-tag allocator with O(1) coalescing and 8-byte payload alignment.
// Block layout (block starts at 4 mod 8, block_size is a multiple of 8):
//   [block + 0              .. block + 4):               size_tag (header)
//   [block + 4              .. block + block_size - 4):  payload (0 mod 8)
//   [block + block_size - 4 .. block + block_size):      size_tag (footer)
// Heap chunks are bracketed by 4-byte in-use sentinel tags (prologue footer
// at chunk_start + 0, epilogue header at chunk_end - 4) so free() coalesces
// unconditionally in O(1) without boundary checks.
#define ALIGN 8
#define ALIGN_MASK (ALIGN - 1)
#define TAG_INUSE 1
#define TAG_MASK (~(size_t)TAG_INUSE)
#define BLOCK_OVERHEAD (2 * sizeof(size_t))

typedef struct FreeNode {
  size_t size_tag;
  struct FreeNode *prev;
  struct FreeNode *next;
} FreeNode;

static FreeNode *s_free_head = NULL;
static char *s_heap_epilogue = NULL;

static inline size_t get_size(size_t tag) {
  return tag & TAG_MASK;
}

static void list_remove(FreeNode *node) {
  if (node->prev) {
    node->prev->next = node->next;
  } else {
    s_free_head = node->next;
  }
  if (node->next) {
    node->next->prev = node->prev;
  }
}

static void list_insert(FreeNode *node) {
  node->prev = NULL;
  node->next = s_free_head;
  if (s_free_head) {
    s_free_head->prev = node;
  }
  s_free_head = node;
}

static inline void set_tags(char *block, size_t size, int inuse) {
  size_t tag = size | (inuse ? TAG_INUSE : 0);
  *(size_t *)block = tag;
  *(size_t *)(block + size - sizeof(size_t)) = tag;
}

static inline void *place_block(char *block,
                                size_t block_size,
                                size_t need,
                                size_t min_block) {
  if (block_size >= need + min_block) {
    size_t remainder = block_size - need;
    set_tags(block, need, 1);
    char *rem_block = block + need;
    set_tags(rem_block, remainder, 0);
    list_insert((FreeNode *)rem_block);
  } else {
    set_tags(block, block_size, 1);
  }
  return (void *)(block + sizeof(size_t));
}

void *malloc(size_t size) {
  // Liblouis treats malloc(0) == NULL as OOM (e.g. lou_translateString.c:348).
  if (size == 0) {
    size = 1;
  }
  if (size > SIZE_MAX - BLOCK_OVERHEAD - ALIGN_MASK) {
    return NULL;
  }
  size_t need = (size + BLOCK_OVERHEAD + ALIGN_MASK) & ~ALIGN_MASK;
  size_t min_block =
      (sizeof(FreeNode) + sizeof(size_t) + ALIGN_MASK) & ~ALIGN_MASK;
  if (need < min_block) {
    need = min_block;
  }

  FreeNode *curr = s_free_head;
  while (curr) {
    size_t curr_size = get_size(curr->size_tag);
    if (curr_size >= need) {
      list_remove(curr);
      return place_block((char *)curr, curr_size, need, min_block);
    }
    curr = curr->next;
  }

  char *block;
  size_t block_size;
  if (!s_heap_epilogue) {
    if (need > SIZE_MAX - BLOCK_OVERHEAD) {
      return NULL;
    }
    size_t chunk_size = need + BLOCK_OVERHEAD;
    if (chunk_size < 65536) {
      chunk_size = 65536;
    }
    char *mem = (char *)sbrk(chunk_size);
    if (mem == (void *)-1) {
      return NULL;
    }
    *(size_t *)mem = TAG_INUSE;  // Prologue sentinel footer.
    block = mem + sizeof(size_t);
    block_size = chunk_size - BLOCK_OVERHEAD;
    s_heap_epilogue = block + block_size;
    *(size_t *)s_heap_epilogue = TAG_INUSE;  // Epilogue sentinel header.
  } else {
    size_t chunk_size = need < 65536 ? 65536 : need;
    char *mem = (char *)sbrk(chunk_size);
    if (mem == (void *)-1) {
      return NULL;
    }
    block = s_heap_epilogue;
    block_size = chunk_size;
    s_heap_epilogue = block + block_size;
    *(size_t *)s_heap_epilogue = TAG_INUSE;
    size_t prev_tag = *(size_t *)(block - sizeof(size_t));
    if (!(prev_tag & TAG_INUSE)) {
      size_t prev_size = get_size(prev_tag);
      block -= prev_size;
      block_size += prev_size;
      list_remove((FreeNode *)block);
    }
  }

  return place_block(block, block_size, need, min_block);
}

void free(void *ptr) {
  if (!ptr) {
    return;
  }
  char *block = (char *)ptr - sizeof(size_t);
  size_t size = get_size(*(size_t *)block);

  size_t prev_tag = *(size_t *)(block - sizeof(size_t));
  if (!(prev_tag & TAG_INUSE)) {
    size_t prev_size = get_size(prev_tag);
    block -= prev_size;
    size += prev_size;
    list_remove((FreeNode *)block);
  }

  char *next_block = block + size;
  size_t next_tag = *(size_t *)next_block;
  if (!(next_tag & TAG_INUSE)) {
    size_t next_size = get_size(next_tag);
    size += next_size;
    list_remove((FreeNode *)next_block);
  }

  set_tags(block, size, 0);
  list_insert((FreeNode *)block);
}

void *calloc(size_t num, size_t size) {
  if (num && size > SIZE_MAX / num) {
    return NULL;
  }
  size_t total = num * size;
  void *p = malloc(total);
  if (p) {
    memset(p, 0, total);
  }
  return p;
}

void *realloc(void *ptr, size_t size) {
  if (!ptr) {
    return malloc(size);
  }
  if (size == 0) {
    free(ptr);
    return NULL;
  }
  if (size > SIZE_MAX - BLOCK_OVERHEAD - ALIGN_MASK) {
    return NULL;
  }
  char *block = (char *)ptr - sizeof(size_t);
  size_t curr_block_size = get_size(*(size_t *)block);
  size_t curr_payload = curr_block_size - BLOCK_OVERHEAD;
  if (size <= curr_payload) {
    return ptr;
  }
  size_t need = (size + BLOCK_OVERHEAD + ALIGN_MASK) & ~ALIGN_MASK;
  size_t min_block =
      (sizeof(FreeNode) + sizeof(size_t) + ALIGN_MASK) & ~ALIGN_MASK;
  if (need < min_block) {
    need = min_block;
  }
  char *next_block = block + curr_block_size;
  size_t next_tag = *(size_t *)next_block;
  if (!(next_tag & TAG_INUSE)) {
    size_t next_size = get_size(next_tag);
    if (curr_block_size + next_size >= need) {
      list_remove((FreeNode *)next_block);
      return place_block(block, curr_block_size + next_size, need, min_block);
    }
  }
  void *new_p = malloc(size);
  if (new_p) {
    memcpy(new_p, ptr, curr_payload);
    free(ptr);
  }
  return new_p;
}

// --- String Functions ---

size_t strlen(const char *s) {
  size_t len = 0;
  while (s[len]) {
    len++;
  }
  return len;
}

char *strcpy(char *dst, const char *src) {
  char *d = dst;
  while ((*d++ = *src++))
    ;
  return dst;
}

char *strcat(char *dst, const char *src) {
  char *d = dst + strlen(dst);
  while ((*d++ = *src++))
    ;
  return dst;
}

int strcmp(const char *s1, const char *s2) {
  while (*s1 && (*s1 == *s2)) {
    s1++;
    s2++;
  }
  return *(const unsigned char *)s1 - *(const unsigned char *)s2;
}

int strcasecmp(const char *s1, const char *s2) {
  while (*s1 && *s2) {
    unsigned char u1 = (unsigned char)*s1;
    unsigned char u2 = (unsigned char)*s2;
    int c1 = (u1 >= 'A' && u1 <= 'Z') ? (u1 + 32) : u1;
    int c2 = (u2 >= 'A' && u2 <= 'Z') ? (u2 + 32) : u2;
    if (c1 != c2) {
      return c1 - c2;
    }
    s1++;
    s2++;
  }
  unsigned char u1 = (unsigned char)*s1;
  unsigned char u2 = (unsigned char)*s2;
  int c1 = (u1 >= 'A' && u1 <= 'Z') ? (u1 + 32) : u1;
  int c2 = (u2 >= 'A' && u2 <= 'Z') ? (u2 + 32) : u2;
  return c1 - c2;
}

int strncasecmp(const char *s1, const char *s2, size_t n) {
  while (n && *s1 && *s2) {
    unsigned char u1 = (unsigned char)*s1;
    unsigned char u2 = (unsigned char)*s2;
    int c1 = (u1 >= 'A' && u1 <= 'Z') ? (u1 + 32) : u1;
    int c2 = (u2 >= 'A' && u2 <= 'Z') ? (u2 + 32) : u2;
    if (c1 != c2) {
      return c1 - c2;
    }
    s1++;
    s2++;
    n--;
  }
  if (!n) {
    return 0;
  }
  unsigned char u1 = (unsigned char)*s1;
  unsigned char u2 = (unsigned char)*s2;
  int c1 = (u1 >= 'A' && u1 <= 'Z') ? (u1 + 32) : u1;
  int c2 = (u2 >= 'A' && u2 <= 'Z') ? (u2 + 32) : u2;
  return c1 - c2;
}

char *strdup(const char *s) {
  size_t len = strlen(s) + 1;
  char *p = (char *)malloc(len);
  if (p) {
    memcpy(p, s, len);
  }
  return p;
}

char *getenv(const char *name) {
  return NULL;
}

void exit(int status) {
  __builtin_trap();
}

// --- Formatting and Stdio Stubs ---

static char s_stderr_buf[1];
FILE *stderr = (FILE *)&s_stderr_buf;
static char s_stdout_buf[1];
FILE *stdout = (FILE *)&s_stdout_buf;

static void emit_char(char *str, size_t size, size_t *total, char c) {
  if (str && size > 0 && *total < size - 1) {
    str[*total] = c;
  }
  (*total)++;
}

static void num_to_str(char *str,
                       size_t size,
                       size_t *total,
                       unsigned long long val,
                       int base,
                       int width,
                       char pad) {
  char buf[32];
  int idx = 0;
  if (val == 0) {
    buf[idx++] = '0';
  } else {
    while (val > 0) {
      int d = val % base;
      buf[idx++] = (d < 10) ? ('0' + d) : ('a' + (d - 10));
      val /= base;
    }
  }
  while (idx < width && idx < (int)sizeof(buf)) {
    buf[idx++] = pad;
  }
  while (idx > 0) {
    emit_char(str, size, total, buf[--idx]);
  }
}

int vsnprintf(char *str, size_t size, const char *format, va_list ap) {
  size_t total = 0;
  while (*format) {
    if (*format == '%') {
      format++;
      char pad = ' ';
      if (*format == '0') {
        pad = '0';
        format++;
      }
      int width = 0;
      while (*format >= '0' && *format <= '9') {
        width = width * 10 + (*format - '0');
        format++;
      }
      while (*format == 'l' || *format == 'z') {
        format++;
      }
      if (!*format) {
        break;
      }
      if (*format == 's') {
        const char *s = va_arg(ap, const char *);
        if (!s) {
          s = "(null)";
        }
        while (*s) {
          emit_char(str, size, &total, *s++);
        }
      } else if (*format == 'd' || *format == 'i') {
        int v = va_arg(ap, int);
        unsigned int uv;
        if (v < 0) {
          emit_char(str, size, &total, '-');
          uv = (unsigned int)(-(long long)v);
        } else {
          uv = (unsigned int)v;
        }
        num_to_str(str, size, &total, uv, 10, width, pad);
      } else if (*format == 'u') {
        unsigned int v = va_arg(ap, unsigned int);
        num_to_str(str, size, &total, v, 10, width, pad);
      } else if (*format == 'x' || *format == 'X') {
        unsigned int v = va_arg(ap, unsigned int);
        num_to_str(str, size, &total, v, 16, width, pad);
      } else if (*format == 'c') {
        char c = (char)va_arg(ap, int);
        emit_char(str, size, &total, c);
      } else if (*format == '%') {
        emit_char(str, size, &total, '%');
      }
      format++;
    } else {
      emit_char(str, size, &total, *format++);
    }
  }
  if (str && size > 0) {
    str[total < size ? total : size - 1] = '\0';
  }
  return (int)total;
}

int snprintf(char *str, size_t size, const char *format, ...) {
  va_list ap;
  va_start(ap, format);
  int ret = vsnprintf(str, size, format, ap);
  va_end(ap);
  return ret;
}

int sprintf(char *str, const char *format, ...) {
  va_list ap;
  va_start(ap, format);
  int ret = vsnprintf(str, SIZE_MAX, format, ap);
  va_end(ap);
  return ret;
}

int printf(const char *format, ...) {
  return 0;
}

int puts(const char *s) {
  return 0;
}

int fprintf(FILE *stream, const char *format, ...) {
  return 0;
}

int vfprintf(FILE *stream, const char *format, va_list ap) {
  return 0;
}

int fflush(FILE *stream) {
  return 0;
}

int fputc(int c, FILE *stream) {
  return c;
}

// --- In-Memory Table Filesystem ---

typedef struct {
  const char *name;
  const char *content;
  size_t size;
} TableEntry;

typedef struct {
  const char *data;
  size_t size;
  size_t pos;
} MemFile;

static TableEntry s_tables[1024];
static int s_num_tables = 0;

__attribute__((visibility("default"))) int load_tables_archive(
    const unsigned char *data,
    size_t total_size) {
  s_num_tables = 0;
  if (!data || total_size < 8) {
    return 0;
  }
  if (data[0] != 'L' || data[1] != 'O' || data[2] != 'U' || data[3] != 'S') {
    return 0;
  }
  unsigned int count;
  memcpy(&count, data + 4, sizeof(unsigned int));
  size_t offset = 8;
  for (unsigned int i = 0; i < count; i++) {
    if (s_num_tables >= 1024 || 2 > total_size - offset) {
      s_num_tables = 0;
      return 0;
    }
    unsigned short name_len;
    memcpy(&name_len, data + offset, sizeof(unsigned short));
    offset += 2;
    if (name_len == 0 || name_len > total_size - offset) {
      s_num_tables = 0;
      return 0;
    }
    const char *name = (const char *)(data + offset);
    if (name[name_len - 1] != '\0') {
      s_num_tables = 0;
      return 0;
    }
    offset += name_len;
    if (4 > total_size - offset) {
      s_num_tables = 0;
      return 0;
    }
    unsigned int file_size;
    memcpy(&file_size, data + offset, sizeof(unsigned int));
    offset += 4;
    if (file_size > total_size - offset) {
      s_num_tables = 0;
      return 0;
    }
    const char *content = (const char *)(data + offset);
    offset += file_size;

    s_tables[s_num_tables].name = name;
    s_tables[s_num_tables].content = content;
    s_tables[s_num_tables].size = file_size;
    s_num_tables++;
  }
  return s_num_tables;
}

static const TableEntry *find_table(const char *name) {
  if (!name) {
    return NULL;
  }
  const char *basename = name;
  for (const char *p = name; *p; p++) {
    if (*p == '/' || *p == '\\') {
      basename = p + 1;
    }
  }
  for (int i = 0; i < s_num_tables; i++) {
    if (strcmp(s_tables[i].name, basename) == 0) {
      return &s_tables[i];
    }
  }
  return NULL;
}

int stat(const char *path, struct stat *buf) {
  const TableEntry *entry = find_table(path);
  if (entry) {
    if (buf) {
      buf->st_mode = S_IFREG;
      buf->st_size = entry->size;
    }
    return 0;
  }
  return -1;
}

FILE *fopen(const char *filename, const char *mode) {
  const TableEntry *entry = find_table(filename);
  if (!entry) {
    return NULL;
  }
  MemFile *f = (MemFile *)malloc(sizeof(MemFile));
  if (!f) {
    return NULL;
  }
  f->data = entry->content;
  f->size = entry->size;
  f->pos = 0;
  return (FILE *)f;
}

int fgetc(FILE *stream) {
  MemFile *f = (MemFile *)stream;
  if (!f || f->pos >= f->size) {
    return EOF;
  }
  return (unsigned char)f->data[f->pos++];
}

int fclose(FILE *stream) {
  if (stream) {
    free(stream);
  }
  return 0;
}

// --- liblouis metadata.c ---

// lou_free() calls this to free the table index of lou_indexTables(). The
// table index is part of metadata.c, which is not built because it lists
// table directories on disk, so there is never an index to free.
void _lou_freeTableIndex(void) {}
