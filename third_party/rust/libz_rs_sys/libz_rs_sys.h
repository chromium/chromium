// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_RUST_LIBZ_RS_SYS_LIBZ_RS_SYS_H_
#define THIRD_PARTY_RUST_LIBZ_RS_SYS_LIBZ_RS_SYS_H_

#include "third_party/zlib/zlib.h"

// The C API exported by `//third_party/rust/libz_rs_sys/v0_6:lib` with the
// `semver-prefix` feature (`LIBZ_RS_SYS_v0_6_x_*`), so that its symbols don't
// collide with `//third_party/zlib` (`Cr_z_*`) or the system zlib without
// requiring custom `rustenv` variables (unsupported by Android Soong / Cronet
// `gn2bp`). Its `z_stream` layout and constants match
// `//third_party/zlib/zlib.h`.
extern "C" {

int LIBZ_RS_SYS_v0_6_x_inflateInit_(z_streamp strm,
                                    const char* version,
                                    int stream_size);
int LIBZ_RS_SYS_v0_6_x_inflateInit2_(z_streamp strm,
                                     int windowBits,
                                     const char* version,
                                     int stream_size);
int LIBZ_RS_SYS_v0_6_x_inflate(z_streamp strm, int flush);
int LIBZ_RS_SYS_v0_6_x_inflateReset(z_streamp strm);
int LIBZ_RS_SYS_v0_6_x_inflateEnd(z_streamp strm);

int LIBZ_RS_SYS_v0_6_x_deflateInit2_(z_streamp strm,
                                     int level,
                                     int method,
                                     int windowBits,
                                     int memLevel,
                                     int strategy,
                                     const char* version,
                                     int stream_size);
int LIBZ_RS_SYS_v0_6_x_deflate(z_streamp strm, int flush);
int LIBZ_RS_SYS_v0_6_x_deflateReset(z_streamp strm);
int LIBZ_RS_SYS_v0_6_x_deflateEnd(z_streamp strm);

}  // extern "C"

inline int Cr_z_rs_inflateInit_(z_streamp strm,
                                const char* version,
                                int stream_size) {
  return LIBZ_RS_SYS_v0_6_x_inflateInit_(strm, version, stream_size);
}

inline int Cr_z_rs_inflateInit2_(z_streamp strm,
                                 int windowBits,
                                 const char* version,
                                 int stream_size) {
  return LIBZ_RS_SYS_v0_6_x_inflateInit2_(strm, windowBits, version,
                                          stream_size);
}

inline int Cr_z_rs_inflate(z_streamp strm, int flush) {
  return LIBZ_RS_SYS_v0_6_x_inflate(strm, flush);
}

inline int Cr_z_rs_inflateReset(z_streamp strm) {
  return LIBZ_RS_SYS_v0_6_x_inflateReset(strm);
}

inline int Cr_z_rs_inflateEnd(z_streamp strm) {
  return LIBZ_RS_SYS_v0_6_x_inflateEnd(strm);
}

inline int Cr_z_rs_deflateInit2_(z_streamp strm,
                                 int level,
                                 int method,
                                 int windowBits,
                                 int memLevel,
                                 int strategy,
                                 const char* version,
                                 int stream_size) {
  return LIBZ_RS_SYS_v0_6_x_deflateInit2_(
      strm, level, method, windowBits, memLevel, strategy, version,
      stream_size);
}

inline int Cr_z_rs_deflate(z_streamp strm, int flush) {
  return LIBZ_RS_SYS_v0_6_x_deflate(strm, flush);
}

inline int Cr_z_rs_deflateReset(z_streamp strm) {
  return LIBZ_RS_SYS_v0_6_x_deflateReset(strm);
}

inline int Cr_z_rs_deflateEnd(z_streamp strm) {
  return LIBZ_RS_SYS_v0_6_x_deflateEnd(strm);
}

#endif  // THIRD_PARTY_RUST_LIBZ_RS_SYS_LIBZ_RS_SYS_H_
