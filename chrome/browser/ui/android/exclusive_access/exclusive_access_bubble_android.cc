// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "exclusive_access_bubble_android.h"

#include "base/android/device_info.h"
#include "base/android/jni_string.h"
#include "base/feature_list.h"
#include "base/strings/string_util.h"
#include "components/fullscreen_control/fullscreen_features.h"
#include "components/url_formatter/elide_url.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/text_elider.h"
#include "ui/strings/grit/ui_strings.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/android/chrome_jni_headers/ExclusiveAccessBubble_jni.h"

namespace {

// Maximum character length for the origin displayed in the Android exclusive
// access notice snackbar. Longer origins are front-elided so that leading
// subdomains cannot push the registrable domain and exit instructions off
// screen.
constexpr size_t kMaxOriginLength = 40;

// The shared strings in `fullscreen_control_strings.grdp` wrap key names in
// `|` (e.g. "press and hold |Esc|") as markup so Desktop's
// `SubtleNotificationView` knows to draw the key inside a rounded keycap box.
// Android renders these strings as plain text in a `Snackbar`, so we strip
// `|` instead of displaying it literally.
constexpr char16_t kKeyNameDelimiter[] = u"|";

std::optional<std::u16string> GetOriginString(const url::Origin& origin) {
  if (origin.opaque() ||
      !base::FeatureList::IsEnabled(features::kFullscreenBubbleShowOrigin)) {
    return std::nullopt;
  }

  std::u16string formatted = url_formatter::FormatOriginForSecurityDisplay(
      origin, url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC);
  if (formatted.size() <= kMaxOriginLength) {
    return formatted;
  }

  return gfx::StringSlicer(formatted, gfx::kEllipsisUTF16,
                           /*elide_in_middle=*/false,
                           /*elide_at_beginning=*/true)
      .CutString(kMaxOriginLength - 1, /*insert_ellipsis=*/true);
}

class BridgeImpl : public ExclusiveAccessBubbleAndroid::Bridge {
 public:
  explicit BridgeImpl(const jni_zero::JavaRef<jobject>& context) {
    if (context) {
      JNIEnv* env = jni_zero::AttachCurrentThread();
      j_bubble_.Reset(Java_ExclusiveAccessBubble_create(env, context));
    }
  }

  ~BridgeImpl() override { Hide(); }

  void Show() override {
    if (j_bubble_) {
      JNIEnv* env = jni_zero::AttachCurrentThread();
      Java_ExclusiveAccessBubble_show(env, j_bubble_);
    }
  }

  void Hide() override {
    if (j_bubble_) {
      JNIEnv* env = jni_zero::AttachCurrentThread();
      Java_ExclusiveAccessBubble_hide(env, j_bubble_);
    }
  }

  void Update(const std::u16string& text,
              bool is_browser_fullscreen_snackbar) override {
    if (j_bubble_) {
      JNIEnv* env = jni_zero::AttachCurrentThread();
      Java_ExclusiveAccessBubble_update(env, j_bubble_, text,
                                        is_browser_fullscreen_snackbar);
    }
  }

  bool IsVisible() const override {
    if (j_bubble_) {
      JNIEnv* env = jni_zero::AttachCurrentThread();
      return Java_ExclusiveAccessBubble_isVisible(env, j_bubble_);
    }
    return false;
  }

  bool IsKeyboardConnected() const override {
    if (j_bubble_) {
      JNIEnv* env = jni_zero::AttachCurrentThread();
      return Java_ExclusiveAccessBubble_isKeyboardConnected(env, j_bubble_);
    }
    return false;
  }

  std::u16string GetCustomFullscreenExitInstruction(
      const std::optional<std::u16string>& origin) const override {
    if (j_bubble_) {
      JNIEnv* env = jni_zero::AttachCurrentThread();
      return Java_ExclusiveAccessBubble_getCustomFullscreenExitInstruction(
                 env, j_bubble_, origin)
          .value_or(std::u16string());
    }
    return std::u16string();
  }

 private:
  jni_zero::ScopedJavaGlobalRef<jobject> j_bubble_;
};
}  // namespace

ExclusiveAccessBubbleAndroid::ExclusiveAccessBubbleAndroid(
    const ExclusiveAccessBubbleParams& params,
    ExclusiveAccessBubbleHideCallback first_hide_callback,
    const jni_zero::ScopedJavaGlobalRef<jobject>& jcontext)
    : ExclusiveAccessBubbleAndroid(params,
                                   std::move(first_hide_callback),
                                   std::make_unique<BridgeImpl>(jcontext)) {}

ExclusiveAccessBubbleAndroid::ExclusiveAccessBubbleAndroid(
    const ExclusiveAccessBubbleParams& params,
    ExclusiveAccessBubbleHideCallback first_hide_callback,
    std::unique_ptr<Bridge> bridge)
    : ExclusiveAccessBubble(params), bridge_(std::move(bridge)) {
  Update(params, std::move(first_hide_callback));
}

ExclusiveAccessBubbleAndroid::~ExclusiveAccessBubbleAndroid() {
  HideImmediately();
}

void ExclusiveAccessBubbleAndroid::Hide() {
  // On Android, the exclusive access notice is managed by a Java-side timer
  // that only starts once the snackbar is visible. We ignore the native
  // timer dismissal here to prevent the notice from being hidden while
  // it is covered by other UI elements.
}

void ExclusiveAccessBubbleAndroid::Show() {
  was_shown_ = true;
  bridge_->Show();
}

void ExclusiveAccessBubbleAndroid::HideImmediately() {
  was_shown_ = false;
  bridge_->Hide();
}

void ExclusiveAccessBubbleAndroid::Update(
    const ExclusiveAccessBubbleParams& params,
    ExclusiveAccessBubbleHideCallback first_hide_callback) {
  CHECK(EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE != params.type || params.has_download,
        base::NotFatalUntil::M162);
  bool already_shown = IsVisible();
  if (params_.type == params.type && params_.origin == params.origin &&
      params_.has_download == params.has_download && !params.force_update &&
      (already_shown || was_shown_)) {
    return;
  }
  was_shown_ = true;

  // notify_overridden_ and has_download are used to change the bubble text to
  // notify the user that a download has/had started, and they need to exit the
  // exclusive access mode to see it, notify_overridden_ slightly changes the
  // text of the bubble based on the following rules:
  // 1. There was a notification visible earlier, and
  // 2. Exactly one of the previous and current notifications has a download,
  //    or the previous notification was about an override itself.
  // If both the previous and current notifications have a download, but
  // neither is an override, then we don't need to show an override.
  if (!params.has_download && !params.origin.opaque()) {
    notify_overridden_ = false;
  } else {
    notify_overridden_ =
        already_shown &&
        (notify_overridden_ || (params.has_download ^ params_.has_download));
  }
  params_.has_download = params.has_download || notify_overridden_;

  // Bubble maybe be reused after timeout.
  RunHideCallbackIfNeeded(ExclusiveAccessBubbleHideReason::kInterrupted);

  first_hide_callback_ = std::move(first_hide_callback);

  // A download notice without a type keeps the current type and origin. Any
  // other update replaces both, so that the origin always belongs to the type.
  if (!params.has_download ||
      params.type != EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE) {
    params_.origin = params.origin;
    params_.type = params.type;
  }
  UpdateBubbleContent(params_.type);
  ShowAndStartTimers();
}

void ExclusiveAccessBubbleAndroid::UpdateBubbleContent(
    ExclusiveAccessBubbleType bubble_type) {
  CHECK(
      params_.has_download || EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE != bubble_type,
      base::NotFatalUntil::M162);

  bool keyboard_connected = bridge_->IsKeyboardConnected();
  std::u16string text = GetBubbleText(bubble_type, keyboard_connected);
  bool is_browser_fullscreen_snackbar =
      !params_.has_download &&
      exclusive_access_bubble::IsExclusiveAccessModeBrowserFullscreen(
          bubble_type);

  bridge_->Update(text, is_browser_fullscreen_snackbar);
}

std::u16string ExclusiveAccessBubbleAndroid::GetBubbleText(
    ExclusiveAccessBubbleType bubble_type,
    bool keyboard_connected) const {
  if (!keyboard_connected) {
    std::optional<std::u16string> origin_string =
        GetOriginString(params_.origin);
    if (!params_.has_download &&
        bubble_type !=
            EXCLUSIVE_ACCESS_BUBBLE_TYPE_POINTERLOCK_EXIT_INSTRUCTION) {
      std::optional<std::u16string> display_origin =
          exclusive_access_bubble::IsExclusiveAccessModeBrowserFullscreen(
              bubble_type)
              ? std::nullopt
              : origin_string;
      std::u16string custom_instruction =
          bridge_->GetCustomFullscreenExitInstruction(display_origin);
      if (!custom_instruction.empty()) {
        return custom_instruction;
      }
    }
    return exclusive_access_bubble::GetInstructionTextForTypeTouchBased(
        bubble_type, origin_string, params_.has_download, notify_overridden_);
  }

  // Android has no browser-fullscreen accelerator (F11 equivalent); Esc is the
  // only hardware-keyboard exit for every exclusive access mode.
  std::u16string text = exclusive_access_bubble::GetInstructionTextForType(
      bubble_type, l10n_util::GetStringUTF16(IDS_APP_ESC_KEY),
      GetOriginString(params_.origin), params_.has_download,
      notify_overridden_);
  base::RemoveChars(text, kKeyNameDelimiter, &text);
  return text;
}

bool ExclusiveAccessBubbleAndroid::IsVisible() const {
  return bridge_->IsVisible();
}

// static
std::optional<std::u16string>
ExclusiveAccessBubbleAndroid::GetOriginStringForTesting(
    const url::Origin& origin) {
  return GetOriginString(origin);
}

void ExclusiveAccessBubbleAndroid::RunHideCallbackIfNeeded(
    ExclusiveAccessBubbleHideReason reason) {
  if (first_hide_callback_) {
    std::move(first_hide_callback_).Run(reason);
  }
}

DEFINE_JNI(ExclusiveAccessBubble)
