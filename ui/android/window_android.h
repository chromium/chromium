// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_ANDROID_WINDOW_ANDROID_H_
#define UI_ANDROID_WINDOW_ANDROID_H_

#include <jni.h>

#include <memory>
#include <string>

#include "base/android/jni_weak_ref.h"
#include "base/android/scoped_java_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "third_party/blink/public/common/page/content_to_visible_time_reporter.h"
#include "ui/android/progress_bar_config.h"
#include "ui/android/ui_android_export.h"
#include "ui/android/ui_android_jni_headers/WindowAndroid_shared_jni.h"
#include "ui/android/view_android.h"
#include "ui/color/color_provider_source.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/vector2d_f.h"
#include "ui/gfx/overlay_transform.h"
#include "ui/native_theme/native_theme_observer.h"

namespace display {
class Display;
class DisplayAndroidManager;
}  // namespace display

namespace ui {

extern UI_ANDROID_EXPORT const float kDefaultMouseWheelTickMultiplier;

class ModalDialogManagerBridge;
class NativeTheme;
class WindowAndroidCompositor;
class WindowAndroidObserver;

// Android implementation of the activity window.
// WindowAndroid is also the root of a ViewAndroid tree.
class UI_ANDROID_EXPORT WindowAndroid : public ViewAndroid,
                                        public ColorProviderSource,
                                        public NativeThemeObserver {
 public:
  // Optional delegate allowing embedders (e.g. //chrome) to customize the
  // ColorProviderKey returned by this window. Owned by this WindowAndroid and
  // destroyed before ColorProviderSource teardown.
  class ColorProviderKeyDelegate {
   public:
    virtual ~ColorProviderKeyDelegate() = default;
    virtual ColorProviderKey CustomizeColorProviderKey(
        ColorProviderKey base_key) const = 0;
  };

  void SetColorProviderKeyDelegate(
      std::unique_ptr<ColorProviderKeyDelegate> delegate);

  // ui::ColorProviderSource:
  const ColorProvider* GetColorProvider() const override;
  RendererColorMap GetRendererColorMap(
      ColorProviderKey::ColorMode color_mode,
      ColorProviderKey::ForcedColors forced_colors) const override;
  ColorProviderKey GetColorProviderKey() const override;

  // ui::NativeThemeObserver:
  void OnNativeThemeUpdated(NativeTheme* observed_theme) override;

  base::android::ScopedJavaLocalRef<jobject> GetContext() const;
  // Intended for unittests only.
  class ScopedWindowAndroidForTesting {
   public:
    ScopedWindowAndroidForTesting(WindowAndroid* window);
    ~ScopedWindowAndroidForTesting();

    WindowAndroid* get() { return window_; }

    void SetModalDialogManager(
        base::android::ScopedJavaLocalRef<jobject> modal_dialog_manager);

    void SetSoftKeyboardVisible(bool visible);

   private:
    raw_ptr<WindowAndroid> window_;
  };

  struct FrameRateVelocityPoint {
    float frame_per_second;
    float dp_per_second;
  };

  struct AdaptiveRefreshRateInfo {
    bool supports_adaptive_refresh_rate = false;
    // Fields below are valid only if `supports_adaptive_refresh_rate` is true.
    float suggested_frame_rate_high = 0.f;
    std::vector<FrameRateVelocityPoint> velocity_mapping;

    AdaptiveRefreshRateInfo();
    AdaptiveRefreshRateInfo(const AdaptiveRefreshRateInfo& other);
    ~AdaptiveRefreshRateInfo();
    AdaptiveRefreshRateInfo& operator=(const AdaptiveRefreshRateInfo& other);
  };

  static WindowAndroid* FromJavaWindowAndroid(
      const base::android::JavaRef<jobject>& jwindow_android);

  WindowAndroid(JNIEnv* env,
                const base::android::JavaRef<JWindowAndroid>& obj,
                int display_id,
                float scroll_factor,
                bool window_is_wide_color_gamut);

  WindowAndroid(const WindowAndroid&) = delete;
  WindowAndroid& operator=(const WindowAndroid&) = delete;

  ~WindowAndroid() override;

  void Destroy(JNIEnv* env);

  base::android::ScopedJavaLocalRef<JWindowAndroid> GetJavaObject();

  void AttachCompositor(WindowAndroidCompositor* compositor);
  void DetachCompositor();

  void AddObserver(WindowAndroidObserver* observer);
  void RemoveObserver(WindowAndroidObserver* observer);

  WindowAndroidCompositor* GetCompositor() { return compositor_; }
  float GetRefreshRate();
  gfx::OverlayTransform GetOverlayTransform();
  std::vector<float> GetSupportedRefreshRates();
  AdaptiveRefreshRateInfo adaptive_refresh_rate_info() const {
    return adaptive_refresh_rate_info_;
  }
  void SetPreferredRefreshRate(float refresh_rate);

  void SetNeedsAnimate();
  void Animate(base::TimeTicks begin_frame_time);
  void OnVisibilityChanged(JNIEnv* env,
                           bool visible);
  void OnOcclusionChanged(JNIEnv* env, bool occluded);
  void OnActivityStopped(JNIEnv* env);
  void OnActivityStarted(JNIEnv* env);
  void OnUpdateRefreshRate(JNIEnv* env,
                           float refresh_rate);
  void OnUpdateDisplayId(JNIEnv* env, int display_id);
  void OnSupportedRefreshRatesUpdated(
      JNIEnv* env,
      const base::android::JavaRef<jfloatArray>& supported_refresh_rates);
  void OnAdaptiveRefreshRateInfoChanged(
      JNIEnv* env,
      bool supports_adaptive_refresh_rate,
      float suggested_frame_rate_high,
      const std::vector<float> frame_per_second,
      const std::vector<float> dp_per_second);
  void OnOverlayTransformUpdated(JNIEnv* env);
  void SendUnfoldLatencyBeginTimestamp(JNIEnv* env, int64_t begin_time);

  void OnWindowPointerLockRelease(JNIEnv* env);

  void OnWindowPositionChanged(JNIEnv* env);

  void ShowToast(const std::string text);

  // Return whether the specified Android permission is granted.
  bool HasPermission(const std::string& permission);
  // Return whether the specified Android permission can be requested by Chrome.
  bool CanRequestPermission(const std::string& permission);

  void set_progress_bar_config_for_testing(ProgressBarConfig config) {
    progress_bar_config_for_testing_ = config;
  }
  ProgressBarConfig GetProgressBarConfig();

  ModalDialogManagerBridge* GetModalDialogManagerBridge();

  // Intended for native browser tests.
  void SetModalDialogManagerForTesting(
      base::android::ScopedJavaLocalRef<jobject> java_modal_dialog_manager);

  // Dispatches KeyEvent to the corresponding Java Activity.
  // `key_event_types` is the bit flags of ui_controls::AcceleratorState.
  bool SendKeyEventsForTesting(KeyboardCode key,
                               int key_event_types,
                               bool shift,
                               bool control,
                               bool alt,
                               bool command);

  float mouse_wheel_scroll_factor() const { return mouse_wheel_scroll_factor_; }

  static std::unique_ptr<ScopedWindowAndroidForTesting> CreateForTesting();

  // This should return the same Display as Screen::GetDisplayNearestWindow
  // except the color space depends on the status of this particular window
  // rather than the display itself.
  // See comment on WindowAndroid.getWindowIsWideColorGamut for details.
  display::Display GetDisplayWithWindowColorSpace();

  void SetWideColorEnabled(bool enabled);

  bool RequestPointerLock(ViewAndroid& view_android);

  bool HasPointerLock(ViewAndroid& view_android);

  void ReleasePointerLock(ViewAndroid& view_android);

  bool SetHasKeyboardCapture(bool keyboard_capture);

  // Returns whether the Android soft keyboard is currently visible for
  // `view_android`, which must belong to this window.
  bool IsSoftKeyboardVisible(ViewAndroid& view_android) const;

  // Returns bounds of this window in global dp coordinates (takes display
  // topology into account).
  std::optional<gfx::Rect> GetBoundsInScreenCoordinates();

  class TestHooks {
   public:
    virtual ~TestHooks() = default;
    virtual std::vector<float> GetSupportedRates() = 0;
    virtual void SetPreferredRate(float refresh_rate) = 0;
  };
  void SetTestHooks(TestHooks* hooks);

  class ScopedSelectionHandles {
   public:
    ScopedSelectionHandles(WindowAndroid* window);
    ~ScopedSelectionHandles();

   private:
    raw_ptr<WindowAndroid> window_;
  };

 private:
  class WindowBeginFrameSource;
  class ScopedOnBeginFrame;
  friend class DisplayAndroidManager;
  friend class WindowBeginFrameSource;

  void Force60HzRefreshRateIfNeeded();

  // ViewAndroid overrides.
  WindowAndroid* GetWindowAndroid() const override;

  // The ID of the display that this window belongs to.
  int display_id() const { return display_id_; }

  base::android::ScopedJavaGlobalRef<JWindowAndroid> java_window_;
  int display_id_;
  const bool window_is_wide_color_gamut_;
  raw_ptr<WindowAndroidCompositor> compositor_;

  std::optional<ProgressBarConfig> progress_bar_config_for_testing_;

  base::ObserverList<WindowAndroidObserver>::Unchecked observer_list_;
  blink::ContentToVisibleTimeReporter content_to_visible_time_recorder_;

  float mouse_wheel_scroll_factor_;

  raw_ptr<TestHooks> test_hooks_ = nullptr;

  int selection_handles_active_count_ = 0;

  raw_ptr<ViewAndroid> pointer_locking_view_ = nullptr;

  AdaptiveRefreshRateInfo adaptive_refresh_rate_info_;

  std::unique_ptr<ColorProviderKeyDelegate> color_provider_key_delegate_;

  base::ScopedObservation<NativeTheme, NativeThemeObserver>
      native_theme_observation_{this};
};

}  // namespace ui

namespace jni_zero {

template <>
struct FromJniTrait<ui::WindowAndroid*, JWindowAndroid> {
  static ui::WindowAndroid* Convert(JavaRef<JWindowAndroid> j_obj) {
    return ui::WindowAndroid::FromJavaWindowAndroid(j_obj);
  }
};

template <>
struct ToJniTrait<JWindowAndroid, ui::WindowAndroid*> {
  static ScopedJavaLocalRef<JWindowAndroid> Convert(ui::WindowAndroid* obj) {
    return obj ? obj->GetJavaObject() : nullptr;
  }
};

}  // namespace jni_zero

#endif  // UI_ANDROID_WINDOW_ANDROID_H_
