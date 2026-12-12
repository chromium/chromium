// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CONTENT_RENDERER_JAVASCRIPT_AUTOFILL_TRACKER_H_
#define COMPONENTS_AUTOFILL_CONTENT_RENDERER_JAVASCRIPT_AUTOFILL_TRACKER_H_

#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "components/autofill/content/renderer/frame_bound_timer.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom.h"
#include "components/autofill/core/common/unique_ids.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_form_control_element.h"

namespace blink {
class WebLocalFrame;
}  // namespace blink

namespace autofill {

// Tracks JavaScript-triggered value changes in form fields to detect potential
// custom JS-based autofill mechanisms like custom address pickers implemented
// by web pages.
class JavaScriptAutofillTracker {
 public:
  // Represents a single JavaScript-triggered value assignment to a form field
  // recorded during the active tracking window.
  struct LogRecord {
    // The renderer ID of the modified form control element.
    FieldRendererId field_id;
    // The value of the field immediately prior to this JavaScript modification.
    std::u16string previous_value;
    // The timestamp when this JavaScript modification occurred.
    base::TimeTicks timestamp;
  };

  // Callback signature invoked when a JS-autofill event is detected.
  using DidDetectCallback = base::RepeatingCallback<void(
      blink::WebFormControlElement trigger_field,
      std::vector<mojom::JavaScriptFieldModificationPtr> field_modifications,
      base::TimeTicks detection_start_timestamp)>;

  JavaScriptAutofillTracker(blink::WebLocalFrame* web_frame,
                            DidDetectCallback callback);
  JavaScriptAutofillTracker(const JavaScriptAutofillTracker&) = delete;
  JavaScriptAutofillTracker& operator=(const JavaScriptAutofillTracker&) =
      delete;
  ~JavaScriptAutofillTracker();

  // Invoked directly from Blink just prior to initiating DOM pointerdown event
  // dispatch, before JavaScript receives the same signal.
  // `target_node` is the innermost hit-tested Blink node that receives the
  // pointerdown event.
  void HandlePointerdown(const blink::WebNode& target_node);

  void OnJavaScriptSetValue(const blink::WebFormControlElement& element,
                            const blink::WebString& old_value);

  // Clears all recorded changes and stops the detection timer.
  void Reset();

 private:
  friend class JavaScriptAutofillTrackerTestApi;

  // Analyzes the recorded changes in `js_logs_` to determine if they constitute
  // a JavaScript autofill event anchored on `trigger_element_id`. If so,
  // invokes `callback_`.
  void DetectJavaScriptAutofill(FieldRendererId trigger_element_id,
                                base::TimeTicks timer_start_timestamp);

  // The owning frame.
  const raw_ref<blink::WebLocalFrame> web_frame_;

  // Callback to notify the owner of a detected JS autofill.
  DidDetectCallback callback_;

  // Log of JavaScript-triggered value changes recorded during the active
  // tracking window (while `timer_` is running), capped at
  // `kJsAutofillMaxFieldsChanged` entries.
  std::vector<LogRecord> js_logs_;

  // Timer used to wait for a sequence of JS changes to complete before
  // analyzing them.
  FrameBoundOneShotTimer timer_{*web_frame_,
                                blink::TaskType::kInternalAutofill};
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CONTENT_RENDERER_JAVASCRIPT_AUTOFILL_TRACKER_H_
