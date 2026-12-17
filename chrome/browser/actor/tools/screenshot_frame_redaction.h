// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_SCREENSHOT_FRAME_REDACTION_H_
#define CHROME_BROWSER_ACTOR_TOOLS_SCREENSHOT_FRAME_REDACTION_H_

#include "base/types/optional_ref.h"

class SkBitmap;

namespace optimization_guide::proto {
class AnnotatedPageContent;
class ContentNode;
class ScreenshotInfo;
}  // namespace optimization_guide::proto

namespace actor {

// Helpers for classifying cross-origin iframes and popups in
// `AnnotatedPageContent` and painting over them in viewport screenshots.

// Returns whether `node` is an iframe whose document has another origin than
// the main document of `page_content`. The model is not given the content of
// such frames, so neither hit-testing nor screenshots may expose them. A frame
// whose content was left out of the page content or could not be read, or whose
// origin is unknown, counts as cross-origin.
bool IsCrossOriginFrame(
    const optimization_guide::proto::ContentNode& node,
    const optimization_guide::proto::AnnotatedPageContent& page_content);

// Returns whether the popup of `page_content` was opened by the page's main
// document. Returns false if either document token is missing.
bool IsPopupOfMainDocument(
    const optimization_guide::proto::AnnotatedPageContent& page_content);

// Paints over, in `screenshot`, the frames of `page_content` whose documents
// have another origin than the page's, so that the model does not see in the
// image what it is not given as page content. `screenshot` is of the viewport
// that `page_content` is of, in the device pixels its geometry is in.
//
// A frame is painted over both where `page_content` has it and where
// `screenshot_info` has it, if provided: the two are captured at the same time
// but not in the same instant. An open popup, e.g. the list of a <select>, is
// painted over too unless the page's main document opened it.
void PaintOverCrossOriginFrames(
    const optimization_guide::proto::AnnotatedPageContent& page_content,
    base::optional_ref<const optimization_guide::proto::ScreenshotInfo>
        screenshot_info,
    SkBitmap& screenshot);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_SCREENSHOT_FRAME_REDACTION_H_
