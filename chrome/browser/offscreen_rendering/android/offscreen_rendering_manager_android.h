// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_OFFSCREEN_RENDERING_ANDROID_OFFSCREEN_RENDERING_MANAGER_ANDROID_H_
#define CHROME_BROWSER_OFFSCREEN_RENDERING_ANDROID_OFFSCREEN_RENDERING_MANAGER_ANDROID_H_

#include <memory>
#include <optional>

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "cc/slim/layer.h"
#include "chrome/browser/offscreen_rendering/android/offscreen_frame_rate_throttler.h"
#include "content/public/browser/android/compositor.h"
#include "content/public/browser/android/compositor_client.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/geometry/size.h"

namespace content {
class WebContents;
}  // namespace content

namespace ui {
class WindowAndroid;
}  // namespace ui

namespace offscreen_rendering {

// Identifies the browser feature acquiring an Android offscreen rendering hold.
// Mapped to histogram suffix strings; not logged numerically.
//
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.chrome.browser.offscreen_rendering
// LINT.IfChange(OffscreenRenderingCaller)
enum class OffscreenRenderingCaller {
  kActorBackground = 0,
  kActorPip = 1,
  kActorWindowStopped = 2,
  kActorHeadlessPage = 3,
  kGlic = 4,
  kTabPicker = 5,
  kDevTools = 6,
  kMaxValue = kDevTools,
};
// LINT.ThenChange(//chrome/browser/offscreen_rendering/android/java/src/org/chromium/chrome/browser/offscreen_rendering/OffscreenRenderingManager.java:OffscreenRenderingCaller)

// Records why an Android offscreen rendering hold ended.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.chrome.browser.offscreen_rendering
// LINT.IfChange(OffscreenRenderingHoldCloseReason)
enum class OffscreenRenderingHoldCloseReason {
  kCleanClose = 0,
  kPageDestroyed = 1,
  kMaxValue = kPageDestroyed,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:OffscreenRenderingHoldCloseReason)

// Move-only RAII token that keeps a WebContents attached to Android's shared
// offscreen compositor until released, destroyed, or the page dies.
// Acquiring, querying (`IsActive()`, `operator bool()`, `web_contents()`),
// releasing, and destroying unreleased holds (including auto-revoked holds)
// must run on `content::BrowserThread::UI`. Empty, moved-from, or released
// holds may be destroyed on any thread.
class ScopedOffscreenRenderingHold {
 public:
  ScopedOffscreenRenderingHold();
  ScopedOffscreenRenderingHold(ScopedOffscreenRenderingHold&& other) noexcept;
  ScopedOffscreenRenderingHold& operator=(ScopedOffscreenRenderingHold&& other);
  ScopedOffscreenRenderingHold(const ScopedOffscreenRenderingHold&) = delete;
  ScopedOffscreenRenderingHold& operator=(const ScopedOffscreenRenderingHold&) =
      delete;
  ~ScopedOffscreenRenderingHold();

  // Releases this caller's hold early. Safe to call multiple times.
  void Release();

  // Returns true if the underlying Java Hold is still active. Returns false if
  // released, revoked, or Java is unavailable.
  bool IsActive() const;

  explicit operator bool() const;

  // Returns the WebContents originally passed to AcquireOffscreenRenderingHold,
  // or null if released or if that WebContents was destroyed.
  content::WebContents* web_contents() const { return web_contents_.get(); }

 private:
  friend ScopedOffscreenRenderingHold AcquireOffscreenRenderingHold(
      content::WebContents* web_contents,
      const gfx::Size& size,
      std::optional<OffscreenRenderingCaller> caller);

  ScopedOffscreenRenderingHold(
      jni_zero::ScopedJavaGlobalRef<jobject> java_hold,
      base::WeakPtr<content::WebContents> web_contents);

  // TODO(crbug.com/560179581): Investigate alternatives to a JNI global ref per
  // active hold (51,200 app-wide limit).
  jni_zero::ScopedJavaGlobalRef<jobject> java_hold_;
  base::WeakPtr<content::WebContents> web_contents_;
};

// Acquires a scoped offscreen rendering hold for `web_contents`.
// If `size` is empty (width <= 0 or height <= 0), Java falls back to the
// current display metrics size. Returns an inactive hold if `web_contents` is
// null, destroyed, or Java is unavailable.
// Temporary default `std::nullopt` until all native callers pass an explicit
// `OffscreenRenderingCaller` in a follow-up CL.
// TODO(crbug.com/560179581): Remove default once callers pass caller.
ScopedOffscreenRenderingHold AcquireOffscreenRenderingHold(
    content::WebContents* web_contents,
    const gfx::Size& size,
    std::optional<OffscreenRenderingCaller> caller = std::nullopt);

// Manages an offscreen compositor and window for rendering WebContents
// outside of the normal view hierarchy. This is primarily used for Actor
// tasks that need to continue rendering while the activity is in a
// background state (like Picture-in-Picture).
class OffscreenRenderingManagerAndroid : public content::CompositorClient {
 public:
  OffscreenRenderingManagerAndroid(::ui::WindowAndroid* window,
                                   int width,
                                   int height);

  ~OffscreenRenderingManagerAndroid() override;

  // Starts offscreen rendering for the given WebContents by attaching its
  // layer to the offscreen compositor's root layer.
  void StartOffscreenRendering(content::WebContents* web_contents,
                               int width,
                               int height);

  // Stops offscreen rendering for the given WebContents.
  void StopOffscreenRendering(content::WebContents* web_contents);

  // content::CompositorClient implementation
  void UpdateLayerTreeHost() override {}
  void DidSwapBuffers(const gfx::Size& swap_size) override {}
  void DidSwapFrame() override {}
  void RecreateSurface() override {}

 private:
  // The offscreen compositor used for rendering.
  std::unique_ptr<content::Compositor> offscreen_compositor_;
  // The root layer of the offscreen compositor.
  scoped_refptr<cc::slim::Layer> root_layer_;
  OffscreenFrameRateThrottler frame_rate_throttler_;
};

}  // namespace offscreen_rendering

#endif  // CHROME_BROWSER_OFFSCREEN_RENDERING_ANDROID_OFFSCREEN_RENDERING_MANAGER_ANDROID_H_
