// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_ASH_MAKO_MAKO_BUBBLE_COORDINATOR_H_
#define CHROME_BROWSER_UI_WEBUI_ASH_MAKO_MAKO_BUBBLE_COORDINATOR_H_

#include <cstdint>
#include <optional>
#include <string_view>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "ui/gfx/geometry/rect.h"

class ApplicationLocaleStorage;
class Profile;
class WebUIContentsWrapper;

namespace ash {

enum class MakoEditorMode {
  kWrite,
  kRewrite,
};

// Class used to manage the state of Mako WebUI bubble contents.
class MakoBubbleCoordinator {
 public:
  // `application_locale_storage` must not be null and must outlive `this`.
  // `on_ui_closed` is run whenever the UI (consent or editor) loaded by the
  // latest LoadConsentUI() or LoadEditorUI() call is closed, for whatever
  // reason. It is not run after `this` is destroyed.
  MakoBubbleCoordinator(
      const ApplicationLocaleStorage* application_locale_storage,
      base::RepeatingClosure on_ui_closed);
  MakoBubbleCoordinator(const MakoBubbleCoordinator&) = delete;
  MakoBubbleCoordinator& operator=(const MakoBubbleCoordinator&) = delete;
  ~MakoBubbleCoordinator();

  void LoadConsentUI(Profile* profile);
  void LoadEditorUI(Profile* profile,
                    MakoEditorMode mode,
                    bool can_fallback_to_center_position,
                    bool feedback_enabled,
                    std::optional<std::string_view> preset_query_id,
                    std::optional<std::string_view> freeform_text);
  void ShowUI();
  void CloseUI();

  bool IsShowingUI() const;

  // Caches the caret bounds of the current text input client (if one is
  // active). This should be called before showing the mako UI, while the text
  // context for the mako UI is focused.
  void CacheContextCaretBounds();

  gfx::Rect context_caret_bounds_for_testing() const {
    return context_caret_bounds_;
  }

 private:
  void OnUIClosing(uint64_t ui_id);

  const raw_ref<const ApplicationLocaleStorage> application_locale_storage_;

  const base::RepeatingClosure on_ui_closed_;

  // Identifies the latest UI loaded. Used to ignore closing notifications from
  // UIs that were already replaced.
  uint64_t current_ui_id_ = 0;

  // Cached context caret bounds at which to anchor the mako UI. This might not
  // correspond to the most recent active text input client's caret bounds, e.g.
  // if the mako UI was triggered from a freeform text input, the cached caret
  // bounds should correspond to the original text context rather than the
  // freeform input text bounds.
  gfx::Rect context_caret_bounds_;

  // TODO(b/300554470): This doesn't seem like the right class to own the
  // contents wrapper and probably won't handle the bubble widget lifetimes
  // correctly. Figure out how WebUI bubbles work, then implement this properly
  // (maybe using a WebUIBubbleManager).
  std::unique_ptr<WebUIContentsWrapper> contents_wrapper_;

  base::WeakPtrFactory<MakoBubbleCoordinator> weak_ptr_factory_{this};
};

}  // namespace ash

#endif  // CHROME_BROWSER_UI_WEBUI_ASH_MAKO_MAKO_BUBBLE_COORDINATOR_H_
