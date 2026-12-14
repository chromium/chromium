// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_PATCHER_H_
#define COMPONENTS_UPDATE_CLIENT_PATCHER_H_

#include "base/functional/callback_forward.h"
#include "base/memory/ref_counted.h"

namespace base {
class File;
}  // namespace base

namespace update_client {

// Applies binary delta patches to opened files. Implementations are safe to
// ref-count across sequences; call patch methods on a blocking sequence.
class Patcher : public base::RefCountedThreadSafe<Patcher> {
 public:
  using PatchCompleteCallback = base::OnceCallback<void(int result)>;

  Patcher(const Patcher&) = delete;
  Patcher& operator=(const Patcher&) = delete;

  // Applies the Puffin patch in `patch_file` to `input_file` and writes the
  // result to `output_file`. All handles must be valid: `input_file` and
  // `patch_file` must be read-only regular files, and `output_file` must be an
  // empty, writable regular file. `is_foreground` requests foreground priority
  // when supported. Invokes `callback` on the calling sequence (synchronously
  // or asynchronously) with `puffin::P_OK` (1) on success or another code on
  // failure.
  virtual void PatchPuffPatch(bool is_foreground,
                              base::File input_file,
                              base::File patch_file,
                              base::File output_file,
                              PatchCompleteCallback callback) const = 0;

  // Applies the Zucchini patch in `patch_file` to `input_file` and writes the
  // result to `output_file`. All handles must be valid: `input_file` and
  // `patch_file` must be read-only regular files, and `output_file` must be an
  // empty, readable and writable regular file (plus
  // `base::File::FLAG_CAN_DELETE_ON_CLOSE` on Windows). `is_foreground`
  // requests foreground priority when supported. Invokes `callback` on the
  // calling sequence (synchronously or asynchronously) with
  // `zucchini::status::kStatusSuccess` (0) on success or a non-zero code on
  // failure. May drop `callback` if the patcher process disconnects.
  virtual void PatchZucchini(bool is_foreground,
                             base::File input_file,
                             base::File patch_file,
                             base::File output_file,
                             PatchCompleteCallback callback) const = 0;

 protected:
  friend class base::RefCountedThreadSafe<Patcher>;
  Patcher() = default;
  virtual ~Patcher() = default;
};

class PatcherFactory : public base::RefCountedThreadSafe<PatcherFactory> {
 public:
  PatcherFactory(const PatcherFactory&) = delete;
  PatcherFactory& operator=(const PatcherFactory&) = delete;

  virtual scoped_refptr<Patcher> Create() const = 0;

 protected:
  friend class base::RefCountedThreadSafe<PatcherFactory>;
  PatcherFactory() = default;
  virtual ~PatcherFactory() = default;
};

}  // namespace update_client

#endif  // COMPONENTS_UPDATE_CLIENT_PATCHER_H_
