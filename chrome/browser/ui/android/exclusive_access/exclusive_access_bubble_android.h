// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_EXCLUSIVE_ACCESS_EXCLUSIVE_ACCESS_BUBBLE_ANDROID_H_
#define CHROME_BROWSER_UI_ANDROID_EXCLUSIVE_ACCESS_EXCLUSIVE_ACCESS_BUBBLE_ANDROID_H_

#include <optional>
#include <string>

#include "chrome/android/chrome_jni_headers/ExclusiveAccessBubble_shared_jni.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_bubble.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_bubble_hide_callback.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/origin.h"

// The android implementation of ExclusiveAccessBubble, this class is used to
// manage the exclusive access bubble for the APIs (fullscreen, keyboard lock &
// pointer lock), actual display logic is handled by the java side.
class ExclusiveAccessBubbleAndroid : public ExclusiveAccessBubble {
 public:
  // Interface for the Java counterpart of ExclusiveAccessBubbleAndroid.
  class Bridge {
   public:
    virtual ~Bridge() = default;
    virtual void Show() = 0;
    virtual void Hide() = 0;
    virtual void Update(const std::u16string& text,
                        bool is_browser_fullscreen_snackbar) = 0;
    virtual bool IsVisible() const = 0;
    virtual bool IsKeyboardConnected() const = 0;
    virtual std::u16string GetCustomFullscreenExitInstruction(
        const std::optional<std::u16string>& origin) const = 0;
  };

  ExclusiveAccessBubbleAndroid(
      const ExclusiveAccessBubbleParams& params,
      ExclusiveAccessBubbleHideCallback first_hide_callback,
      jni_zero::JavaRef<JExclusiveAccessContext> jcontext);

  // Test-only constructor which is called directly to inject a Mock Bridge.
  ExclusiveAccessBubbleAndroid(
      const ExclusiveAccessBubbleParams& params,
      ExclusiveAccessBubbleHideCallback first_hide_callback,
      std::unique_ptr<Bridge> bridge);

  ExclusiveAccessBubbleAndroid(const ExclusiveAccessBubbleAndroid&) = delete;
  ExclusiveAccessBubbleAndroid& operator=(const ExclusiveAccessBubbleAndroid&) =
      delete;

  ~ExclusiveAccessBubbleAndroid() override;

  // Updates and re/shows the exclusive access bubble based on the given params,
  // if the bubble is already shown with the same content, then it will not be
  // updated.
  void Update(const ExclusiveAccessBubbleParams& params,
              ExclusiveAccessBubbleHideCallback first_hide_callback);

  // If popup is visible, hides |popup_| before the bubble automatically hides
  // itself.
  void HideImmediately();

  // Returns whether the popup is visible.
  bool IsVisible() const;

  // Formats and budgets the origin to at most 40 characters for display in the
  // exclusive access notice, front-eliding subdomain labels if necessary.
  // Returns std::nullopt if the origin is opaque or if
  // features::kFullscreenBubbleShowOrigin is disabled.
  static std::optional<std::u16string> GetOriginStringForTesting(
      const url::Origin& origin);

 private:
  // ExclusiveAccessBubble:
  void Hide() override;
  void Show() override;

  void UpdateBubbleContent(ExclusiveAccessBubbleType bubble_type);
  void RunHideCallbackIfNeeded(ExclusiveAccessBubbleHideReason reason);

  std::u16string GetBubbleText(ExclusiveAccessBubbleType bubble_type,
                               bool keyboard_connected) const;

  bool notify_overridden_ = false;
  bool was_shown_ = false;
  ExclusiveAccessBubbleHideCallback first_hide_callback_;

  std::unique_ptr<Bridge> bridge_;
};

#endif  // CHROME_BROWSER_UI_ANDROID_EXCLUSIVE_ACCESS_EXCLUSIVE_ACCESS_BUBBLE_ANDROID_H_
