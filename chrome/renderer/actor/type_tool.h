// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_RENDERER_ACTOR_TYPE_TOOL_H_
#define CHROME_RENDERER_ACTOR_TYPE_TOOL_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/renderer/actor/click_dispatcher.h"
#include "chrome/renderer/actor/key_dispatcher.h"
#include "chrome/renderer/actor/tool_base.h"
#include "components/actor/core/task_id.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/platform/web_input_event_result.h"
#include "third_party/blink/public/web/web_element.h"
#include "third_party/blink/public/web/web_node.h"

namespace blink {
class WebLocalFrame;
class WebWidget;
}  // namespace blink

namespace content {
class RenderFrame;
}  // namespace content

namespace actor {

class Journal;

// A tool that simulates typing text into a target DOM node.
class TypeTool : public ToolBase {
 public:
  TypeTool(content::RenderFrame& frame,
           TaskId task_id,
           Journal& journal,
           mojom::TypeActionPtr action,
           mojom::ToolTargetPtr target,
           mojom::ObservedToolTargetPtr observed_target);
  ~TypeTool() override;

  // actor::ToolBase
  ValidationResult Validate() override;
  void Execute(ToolFinishedCallback callback) override;
  void Cancel() override;
  std::string DebugString() const override;
  bool SupportsPaintStability() const override;

 private:
  // State captured when DispatchSelectAllChord() ran.
  struct ChordOutcome {
    bool handled_by_page = false;
    bool post_editable = false;
    bool post_is_native_editable = false;
  };

  // Return true if input text can be procssed into a series of keypresses.
  bool ProcessInputText(
      std::vector<KeyDispatcher::KeyParams>& key_sequence) const;
  KeyDispatcher::KeyParams GetBackspaceKeyParams() const;
  KeyDispatcher::KeyParams GetEnterKeyParams() const;
  KeyDispatcher::KeyParams GetSelectAllKeyParams() const;
  std::optional<KeyDispatcher::KeyParams> GetKeyParamsForChar(char16_t c) const;
  // Returns std::nullopt when the keyboard Select-All chord should be used, or
  // a short reason string explaining why it was skipped. Must only be called
  // when kActorTypeToolKeyboardSelectAll is enabled, `action_->mode` is
  // kDeleteExisting, the target is not a popup, and `focused_element` is
  // non-null and editable (guaranteed by the caller).
  std::optional<std::string_view> GetKeyboardSelectAllSkipReason(
      blink::WebLocalFrame& focused_frame,
      const blink::WebElement& focused_element,
      const blink::WebNode& click_hit_node,
      bool click_excluded_surface,
      bool is_native_editable,
      bool can_simulate_typing) const;
  // Dispatches a 2-event platform Select-All chord (no kChar) and applies
  // result-keyed native fallbacks. Returns true if the page handled keydown
  // (kHandledApplication). Callers must check a WeakPtr to `this` before
  // inspecting the return value, as dispatch may synchronously destroy `this`.
  base::expected<bool, mojom::ActionResultPtr> DispatchSelectAllChord(
      bool is_native_editable);
  blink::WebInputEventResult CreateAndDispatchKeyEvent(
      blink::WebWidget& widget,
      blink::WebInputEvent::Type type,
      KeyDispatcher::KeyParams key_params);
  mojom::ActionResultPtr SimulateKeyPress(KeyDispatcher::KeyParams params);

  void OnFocusingClickComplete(blink::WebNode click_hit_node,
                               bool click_excluded_surface,
                               ToolFinishedCallback callback,
                               mojom::ActionResultPtr click_result);
  void PasteTextFallback(bool in_editing_context,
                         const blink::WebElement& focused_element,
                         const std::optional<ChordOutcome>& chord_outcome,
                         bool had_selection,
                         ToolFinishedCallback callback);
  void OnClearComplete(blink::WebElement cleared_element,
                       ToolFinishedCallback callback,
                       mojom::ActionResultPtr clear_result);
  void OnPostClearClickComplete(ToolFinishedCallback callback,
                                mojom::ActionResultPtr click_result);

  mojom::TypeActionPtr action_;

  // Null until validation is completed.
  std::optional<ResolvedTarget> resolved_target_;

  // Used when typing incrementally.
  std::vector<KeyDispatcher::KeyParams> key_sequence_;

  std::optional<ClickDispatcher> click_dispatcher_;
  std::optional<KeyDispatcher> key_dispatcher_;

  base::WeakPtrFactory<TypeTool> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_RENDERER_ACTOR_TYPE_TOOL_H_
