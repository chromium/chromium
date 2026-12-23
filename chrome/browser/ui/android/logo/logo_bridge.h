// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_LOGO_LOGO_BRIDGE_H_
#define CHROME_BROWSER_UI_ANDROID_LOGO_LOGO_BRIDGE_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/android/logo/jni_headers/LogoBridge_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

class Profile;

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace search_provider_logos {
class LogoService;
}  // namespace search_provider_logos

// The C++ counterpart to LogoBridge.java. Enables Java code to access the
// default search provider's logo.
class LogoBridge {
 public:
  explicit LogoBridge(Profile* profile);

  LogoBridge(const LogoBridge&) = delete;
  LogoBridge& operator=(const LogoBridge&) = delete;

  ~LogoBridge();

  // Gets the current non-animated logo (downloading it if necessary) and passes
  // it to the observer.
  // The observer's |onLogoAvailable| is guaranteed to be called at least once:
  // a) A cached doodle is available.
  // b) A new doodle is available.
  // c) Not having a doodle was revalidated.
  void GetCurrentLogo(
      jni_zero::JavaRef<JLogoBridge_LogoObserver> j_logo_observer);

  // Pings `log_url` to record a doodle impression. Passes returned
  // click-tracking parameters to `j_callback`.
  void RecordImpression(
      std::string_view log_url,
      jni_zero::JavaRef<JLogoBridge_ImpressionCallback> j_callback);

 private:
  friend class LogoBridgeTest;

  using ImpressionCallback =
      base::OnceCallback<void(std::optional<std::string> target_url_params,
                              std::optional<std::string> interaction_log_url)>;

  // Core implementation of `RecordImpression()` without JNI types for C++ unit
  // testing. Does not run `callback` if `log_url` is invalid or `this` is
  // destroyed before the request completes.
  void RecordImpressionInternal(std::string_view log_url,
                                ImpressionCallback callback);

  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
  raw_ptr<search_provider_logos::LogoService> logo_service_;

  base::WeakPtrFactory<LogoBridge> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_ANDROID_LOGO_LOGO_BRIDGE_H_
