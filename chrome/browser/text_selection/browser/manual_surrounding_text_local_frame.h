// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_BROWSER_MANUAL_SURROUNDING_TEXT_LOCAL_FRAME_H_
#define CHROME_BROWSER_TEXT_SELECTION_BROWSER_MANUAL_SURROUNDING_TEXT_LOCAL_FRAME_H_

#include <stdint.h>

#include <string>

#include "base/containers/circular_deque.h"
#include "content/public/test/fake_local_frame.h"

namespace text_selection {

// Test double for `blink::mojom::LocalFrame` that queues each
// `GetTextSurroundingSelection` callback until the test explicitly replies in
// FIFO order. Callers must disconnect the frame pipe (e.g., via
// `DeleteContents()` + flushing the UI run loop) before destroying this object
// while the `BrowserTaskEnvironment` is still alive so bound receivers and any
// remaining Mojo responder callbacks tear down on the valid sequence.
class ManualSurroundingTextLocalFrame : public content::FakeLocalFrame {
 public:
  ManualSurroundingTextLocalFrame();
  ManualSurroundingTextLocalFrame(const ManualSurroundingTextLocalFrame&) =
      delete;
  ManualSurroundingTextLocalFrame& operator=(
      const ManualSurroundingTextLocalFrame&) = delete;
  ~ManualSurroundingTextLocalFrame() override;

  void GetTextSurroundingSelection(
      uint32_t max_length,
      GetTextSurroundingSelectionCallback callback) override;

  bool has_pending_callback() const { return !pending_callbacks_.empty(); }

  void Reply(const std::u16string& text, uint32_t start, uint32_t end);

 private:
  base::circular_deque<GetTextSurroundingSelectionCallback> pending_callbacks_;
};

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_BROWSER_MANUAL_SURROUNDING_TEXT_LOCAL_FRAME_H_
