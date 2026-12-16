// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ZUCCHINI_ELEMENT_DETECTION_H_
#define COMPONENTS_ZUCCHINI_ELEMENT_DETECTION_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string_view>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "components/zucchini/buffer_view.h"
#include "components/zucchini/image_utils.h"

namespace zucchini {

class Disassembler;

// Describes an enabled executable type and its supported disassembler version.
struct DisassemblerVersionInfo {
  ExecutableType exe_type;
  std::string_view name;
  uint16_t version;
};

// Returns version metadata for all enabled executable types in this build.
base::span<const DisassemblerVersionInfo> GetSupportedDisassemblers();

// Attempts to detect an executable located at start of |image|. If found,
// returns the corresponding disassembler. Otherwise returns null.
std::unique_ptr<Disassembler> MakeDisassemblerWithoutFallback(
    ConstBufferView image);

// Attempts to create a disassembler corresponding to |exe_type| and initialize
// it with |image|, On failure, returns null.
std::unique_ptr<Disassembler> MakeDisassemblerOfType(ConstBufferView image,
                                                     ExecutableType exe_type);

// Returns the version associated with disassembler of type |exe_type|.
uint16_t DisassemblerVersionOfType(ExecutableType exe_type);

// Attempts to detect an element associated with |image| and returns it, or
// returns nullopt if no element is detected.
using ElementDetector =
    base::RepeatingCallback<std::optional<Element>(ConstBufferView image)>;

// Implementation of ElementDetector using disassemblers.
std::optional<Element> DetectElementFromDisassembler(ConstBufferView image);

// A class to scan through an image and iteratively detect elements.
class ElementFinder {
 public:
  // Scans `image` starting from `init_pos`. `init_pos` is an unvalidated
  // caller-supplied scan start (for example, from -start-scan-at) and is
  // clamped to `image.size()`. `kOffsetBound` is the maximum supported image
  // size (see `offset_t` in image_utils.h); finds no elements if `image` is
  // larger.
  ElementFinder(ConstBufferView image,
                ElementDetector detector,
                offset_t init_pos);
  ElementFinder(const ElementFinder&) = delete;
  ElementFinder& operator=(const ElementFinder&) = delete;
  ~ElementFinder();

  // Scans for the next executable using |detector_|. Returns the next element
  // found, or nullopt if no more element can be found.
  std::optional<Element> GetNext();

 private:
  ConstBufferView image_;
  ElementDetector detector_;
  offset_t pos_ = 0;
};

}  // namespace zucchini

#endif  // COMPONENTS_ZUCCHINI_ELEMENT_DETECTION_H_
