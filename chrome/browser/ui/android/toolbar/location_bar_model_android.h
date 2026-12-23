// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_TOOLBAR_LOCATION_BAR_MODEL_ANDROID_H_
#define CHROME_BROWSER_UI_ANDROID_TOOLBAR_LOCATION_BAR_MODEL_ANDROID_H_

#include <memory>

#include "chrome/browser/ui/android/toolbar/jni_headers/LocationBarModel_shared_jni.h"
#include "chrome/browser/ui/toolbar/chrome_location_bar_model_delegate.h"
#include "components/omnibox/browser/location_bar_model.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}  // namespace content

// Owns a LocationBarModel and provides a way for Java to interact with it.
class LocationBarModelAndroid : public ChromeLocationBarModelDelegate {
 public:
  LocationBarModelAndroid() = delete;

  explicit LocationBarModelAndroid(jni_zero::JavaRef<JLocationBarModel> obj);

  LocationBarModelAndroid(const LocationBarModelAndroid&) = delete;
  LocationBarModelAndroid& operator=(const LocationBarModelAndroid&) = delete;

  ~LocationBarModelAndroid() override;

  std::u16string GetFormattedFullURL();
  std::u16string GetURLForDisplay();
  GURL GetUrlOfVisibleNavigationEntry();
  int32_t GetPageClassification(bool is_prefetch) const;

  // ChromeLocationBarModelDelegate:
  content::WebContents* GetActiveWebContents() const override;
  bool IsNewTabPage() const override;
  bool ShouldTrimDisplayUrlAfterHostName() const override;

 protected:
  virtual bool IsToolbarUiRefactorEnabled() const;

 private:
  std::unique_ptr<LocationBarModel> location_bar_model_;
  jni_zero::ScopedJavaGlobalRef<JLocationBarModel> java_object_;
};

#endif  // CHROME_BROWSER_UI_ANDROID_TOOLBAR_LOCATION_BAR_MODEL_ANDROID_H_
