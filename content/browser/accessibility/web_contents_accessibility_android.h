// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_ACCESSIBILITY_WEB_CONTENTS_ACCESSIBILITY_ANDROID_H_
#define CONTENT_BROWSER_ACCESSIBILITY_WEB_CONTENTS_ACCESSIBILITY_ANDROID_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/sequence_checker.h"
#include "content/browser/accessibility/web_contents_accessibility_helper.h"
#include "content/common/content_export.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/accessibility/ax_enums.mojom-forward.h"

namespace ui {
class AXMode;
class AXTreeManager;
}  // namespace ui

namespace content {

class BrowserAccessibilityAndroid;
class BrowserAccessibilityManagerAndroid;
class RenderFrameHost;
class ScopedAccessibilityMode;
class WebContents;
class WebContentsImpl;

// Delegate for `WebContentsAccessibilityHelper` on the UI thread for a live
// `WebContents`. It gets the page's root manager directly from
// `WebContentsImpl`, owns the page's `ScopedAccessibilityMode` (and any
// attached inner `WebContents` modes), and registers `helper_` with the page's
// `RenderWidgetHostViewAndroid`.
//
// Owned by `Connector`, and destroyed together when the associated web contents
// is destroyed.
class CONTENT_EXPORT WebContentsAccessibilityAndroid final
    : public WebContentsAccessibilityHelper::Delegate,
      public WebContentsObserver {
 public:
  explicit WebContentsAccessibilityAndroid(WebContents* web_contents);

  WebContentsAccessibilityAndroid(const WebContentsAccessibilityAndroid&) =
      delete;
  WebContentsAccessibilityAndroid& operator=(
      const WebContentsAccessibilityAndroid&) = delete;

  ~WebContentsAccessibilityAndroid() override;

  WebContentsAccessibilityHelper& helper() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return helper_;
  }

  // WebContentsObserver:
  void InnerWebContentsAttached(WebContents* inner_web_contents,
                                RenderFrameHost* render_frame_host) override;

  // WebContentsAccessibilityHelper::Delegate:
  BrowserAccessibilityManagerAndroid* GetRootBrowserAccessibilityManager()
      const override;
  ui::AXMode GetAccessibilityModeForMetrics() const override;
  void SetScopedAXMode(std::optional<ui::AXMode> mode) override;
  void ReEnableRendererAccessibility(WebContents* web_contents) override;
  bool PerformEditAction(BrowserAccessibilityAndroid& node,
                         ax::mojom::Action action) override;
  void OnJavaObjectDeleteEarly() override;
  bool HasScopedAXModeForTesting() const override;
  bool IsLoadingForTesting() const override;
  bool IsChildTreeLoadedForTesting(
      const ui::AXTreeManager& child_manager) const override;

 private:
  void UpdateInnerScopedAccessibilityModes()
      VALID_CONTEXT_REQUIRED(sequence_checker_);

  SEQUENCE_CHECKER(sequence_checker_);

  raw_ptr<WebContentsImpl> web_contents_ GUARDED_BY_CONTEXT(sequence_checker_);

  std::unique_ptr<ScopedAccessibilityMode> scoped_accessibility_mode_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // ScopedAccessibilityMode instances for attached inner WebContents (e.g.
  // GuestView / SlimWebViewGuest), which do not have their own Java
  // WebContentsAccessibilityImpl and delegate to the outer instance.
  std::vector<std::unique_ptr<ScopedAccessibilityMode>>
      inner_scoped_accessibility_modes_ GUARDED_BY_CONTEXT(sequence_checker_);

  // Manages the connection between web contents and the `RenderFrameHost` that
  // receives accessibility events. Owns itself, and is destroyed upon
  // `WebContentsObserver::WebContentsDestroyed()`.
  class Connector;
  raw_ptr<Connector> connector_ GUARDED_BY_CONTEXT(sequence_checker_) = nullptr;

  // Declared last so `~WebContentsAccessibilityHelper()` runs first (notifying
  // Java and resetting the root manager's pointer) before
  // `inner_scoped_accessibility_modes_` and `scoped_accessibility_mode_` reset.
  WebContentsAccessibilityHelper helper_ GUARDED_BY_CONTEXT(sequence_checker_){
      *this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_ACCESSIBILITY_WEB_CONTENTS_ACCESSIBILITY_ANDROID_H_
