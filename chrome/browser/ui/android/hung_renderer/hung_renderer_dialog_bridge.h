// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_HUNG_RENDERER_HUNG_RENDERER_DIALOG_BRIDGE_H_
#define CHROME_BROWSER_UI_ANDROID_HUNG_RENDERER_HUNG_RENDERER_DIALOG_BRIDGE_H_

#include <memory>
#include <string>
#include <vector>

class SkBitmap;

namespace ui {
class WindowAndroid;
}  // namespace ui

// Abstracts the Java ModalDialogManager presentation layer for the Page
// Unresponsive dialog. Destroying the bridge dismisses any showing dialog
// without invoking Delegate callbacks.
class HungRendererDialogBridge {
 public:
  class Delegate {
   public:
    Delegate(const Delegate&) = delete;
    Delegate& operator=(const Delegate&) = delete;
    virtual ~Delegate() = default;

    // Called when the user selects Wait to extend the hang timeout.
    virtual void OnWait() = 0;
    // Called when the user selects Exit to terminate the hung renderer.
    virtual void OnExitPages() = 0;
    // Called when the user dismisses the dialog via back, Escape, or scrim tap.
    virtual void OnUserDismissed() = 0;
    // Called when Android dismisses the dialog (tab switch, nav, teardown).
    virtual void OnSystemDismissed() = 0;

   protected:
    Delegate() = default;
  };

  // Creates a bridge backed by Android's modal dialog UI. `delegate` must be
  // non-null and outlive the returned bridge.
  static std::unique_ptr<HungRendererDialogBridge> Create(Delegate* delegate);

  HungRendererDialogBridge(const HungRendererDialogBridge&) = delete;
  HungRendererDialogBridge& operator=(const HungRendererDialogBridge&) = delete;
  virtual ~HungRendererDialogBridge() = default;

  // Dismisses any showing dialog and shows a new one in `window_android`
  // (which may be null, returning false). `page_titles` and `page_favicons`
  // must have equal length; empty `SkBitmap` entries use a fallback icon.
  virtual bool Show(ui::WindowAndroid* window_android,
                    const std::u16string& title,
                    const std::u16string& message,
                    const std::u16string& wait_button_text,
                    const std::u16string& exit_button_text,
                    const std::vector<std::u16string>& page_titles,
                    const std::vector<SkBitmap>& page_favicons) = 0;

  // Dismisses any showing dialog without invoking Delegate callbacks.
  virtual void Dismiss() = 0;

 protected:
  HungRendererDialogBridge() = default;
};

#endif  // CHROME_BROWSER_UI_ANDROID_HUNG_RENDERER_HUNG_RENDERER_DIALOG_BRIDGE_H_
