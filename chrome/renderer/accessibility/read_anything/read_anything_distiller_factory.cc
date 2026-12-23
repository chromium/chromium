// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/accessibility/read_anything/read_anything_distiller_factory.h"

#include <memory>
#include <utility>

#include "chrome/common/read_anything/read_anything_webui_enums.mojom-shared.h"
#include "chrome/renderer/accessibility/read_anything/read_anything_distiller.h"
#include "chrome/renderer/accessibility/read_anything/read_anything_readability_distiller.h"
#include "chrome/renderer/accessibility/read_anything/read_anything_screen2x_distiller.h"

ReadAnythingDistillerFactory::ReadAnythingDistillerFactory(
    content::RenderFrame* render_frame,
    ScreenAIReadinessCallback is_screen_ai_ready_callback,
    RequestReadabilityDistillationCallback request_distillation_callback)
    : render_frame_(render_frame),
      is_screen_ai_ready_callback_(std::move(is_screen_ai_ready_callback)),
      request_distillation_callback_(std::move(request_distillation_callback)) {
}

ReadAnythingDistillerFactory::~ReadAnythingDistillerFactory() = default;

std::unique_ptr<ReadAnythingDistiller>
ReadAnythingDistillerFactory::CreateDistiller(
    read_anything::mojom::DistillationMethod method,
    ReadAnythingDistiller::DistillationCompleteCallback on_complete_callback) {
  switch (method) {
    case read_anything::mojom::DistillationMethod::kScreen2x:
      return std::make_unique<Screen2xDistiller>(
          render_frame_, is_screen_ai_ready_callback_,
          std::move(on_complete_callback));
    case read_anything::mojom::DistillationMethod::kReadability:
      return std::make_unique<ReadabilityDistiller>(
          request_distillation_callback_, std::move(on_complete_callback));
  }
}
