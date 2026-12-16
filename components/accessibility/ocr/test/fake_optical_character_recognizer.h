// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ACCESSIBILITY_OCR_TEST_FAKE_OPTICAL_CHARACTER_RECOGNIZER_H_
#define COMPONENTS_ACCESSIBILITY_OCR_TEST_FAKE_OPTICAL_CHARACTER_RECOGNIZER_H_

#include <optional>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "build/build_config.h"
#include "components/accessibility/ocr/optical_character_recognizer.h"
#include "services/screen_ai/public/mojom/screen_ai_service.mojom.h"
#include "ui/accessibility/ax_node_id_forward.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ui/accessibility/ax_tree_update_forward.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

class SkBitmap;

namespace screen_ai {

class FakeOpticalCharacterRecognizer : public OpticalCharacterRecognizer {
 public:
  static scoped_refptr<screen_ai::FakeOpticalCharacterRecognizer> Create(
      bool empty_ax_tree_update_result);

  // OpticalCharacterRecognizer:
  void PerformOCR(
      const SkBitmap& image,
      base::OnceCallback<void(mojom::VisualAnnotationPtr)> callback) override;
#if BUILDFLAG(IS_CHROMEOS)
  void PerformOCR(const SkBitmap& image,
                  base::OnceCallback<void(const ui::AXTreeUpdate& tree_update)>
                      callback) override;
#endif
  void FlushForTesting() override;

  void set_ready(std::optional<bool> ready) { ready_ = ready; }
  void set_defer_perform_ocr(bool defer) { defer_perform_ocr_ = defer; }
  void FlushDeferredPerformOcr();

  void set_visual_annotation_result(
      mojom::VisualAnnotationPtr visual_annotation_result) {
    visual_annotation_result_ = std::move(visual_annotation_result);
  }

 private:
  template <typename T, typename... Args>
  friend scoped_refptr<T> base::MakeRefCounted(Args&&... args);

  explicit FakeOpticalCharacterRecognizer(bool return_empty);
  ~FakeOpticalCharacterRecognizer() override;

  // A negative ID for ui::AXNodeID needs to start from
  // ui::kFirstGeneratedRendererNodeID to avoid colliding with browser-reserved
  // generated node IDs.
  ui::AXNodeID next_node_id_ = ui::kFirstGeneratedRendererNodeID;

  // True if the AX tree update result for `PerformOCR` should be empty.
  bool empty_ax_tree_update_result_;

  bool defer_perform_ocr_ = false;
  std::vector<base::OnceCallback<void(mojom::VisualAnnotationPtr)>>
      deferred_callbacks_;

  // Used to set a fake visual annotation result for `PerformOCR`.
  mojom::VisualAnnotationPtr visual_annotation_result_;
};

}  // namespace screen_ai

#endif  // COMPONENTS_ACCESSIBILITY_OCR_TEST_FAKE_OPTICAL_CHARACTER_RECOGNIZER_H_
