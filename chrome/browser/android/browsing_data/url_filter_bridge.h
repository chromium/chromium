// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_BROWSING_DATA_URL_FILTER_BRIDGE_H_
#define CHROME_BROWSER_ANDROID_BROWSING_DATA_URL_FILTER_BRIDGE_H_

#include "base/functional/callback.h"
#include "chrome/android/chrome_jni_headers/UrlFilterBridge_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

class GURL;

// A wrapper for GURL->bool predicate used to filter browsing data for deletion
// on Android.
class UrlFilterBridge {
 public:
  // Must be allocated with new; ownership passes to the Java object.
  explicit UrlFilterBridge(
      const base::RepeatingCallback<bool(const GURL&)>& url_filter);

  UrlFilterBridge(const UrlFilterBridge&) = delete;
  UrlFilterBridge& operator=(const UrlFilterBridge&) = delete;

  ~UrlFilterBridge();

  // Whether |jurl| is matched by this filter.
  bool MatchesUrl(const std::string& url_spec) const;

  // The Java counterpart of this object.
  const jni_zero::ScopedJavaGlobalRef<JUrlFilterBridge>& j_bridge() const {
    return j_bridge_;
  }

 private:
  // The wrapped native filter.
  base::RepeatingCallback<bool(const GURL&)> url_filter_;

  // The Java counterpart of this C++ object.
  jni_zero::ScopedJavaGlobalRef<JUrlFilterBridge> j_bridge_;
};

#endif  // CHROME_BROWSER_ANDROID_BROWSING_DATA_URL_FILTER_BRIDGE_H_
