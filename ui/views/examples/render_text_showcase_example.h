// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_EXAMPLES_RENDER_TEXT_SHOWCASE_EXAMPLE_H_
#define UI_VIEWS_EXAMPLES_RENDER_TEXT_SHOWCASE_EXAMPLE_H_

#include "ui/views/examples/example_base.h"
#include "ui/views/examples/example_descriptor.h"
#include "ui/views/examples/views_examples_export.h"

namespace views::examples {

// Displays a sticker-sheet pane exercising `gfx::RenderText` rendering options
// (fonts, weights, styles, colors, strokes, shadows, fade, BiDi/RTL,
// selections, obscured text, display offset, eliding, multiline wrapping,
// complex scripts, and emoji) for Skia Gold pixel tests in
// `views_examples_unittests`.
class VIEWS_EXAMPLES_EXPORT RenderTextShowcaseExample : public ExampleBase {
 public:
  enum class Pane {
    kFontsAndStyles,
    kColorsStrokeShadowsFade,
    kBidiAndDirectionality,
    kSelectionObscuredOffset,
    kElidingAndTruncation,
    kMultilineAndWrapping,
    kComplexScriptsAndEmoji,
  };

  static ExampleDescriptor MakeDescriptor(Pane pane);

  explicit RenderTextShowcaseExample(Pane pane);

  RenderTextShowcaseExample(const RenderTextShowcaseExample&) = delete;
  RenderTextShowcaseExample& operator=(const RenderTextShowcaseExample&) =
      delete;

  ~RenderTextShowcaseExample() override;

  // ExampleBase:
  void CreateExampleView(View* container) override;

 private:
  const Pane pane_;
};

}  // namespace views::examples

#endif  // UI_VIEWS_EXAMPLES_RENDER_TEXT_SHOWCASE_EXAMPLE_H_
