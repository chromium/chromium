// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_BROWSER_WINDOW_PUBLIC_GLOBAL_BROWSER_COLLECTION_PLATFORM_DELEGATE_H_
#define CHROME_BROWSER_UI_BROWSER_WINDOW_PUBLIC_GLOBAL_BROWSER_COLLECTION_PLATFORM_DELEGATE_H_

#include "build/build_config.h"

#if BUILDFLAG(IS_ANDROID)
#include <stdint.h>

#include <memory>
#else
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#endif  // BUILDFLAG(IS_ANDROID)

#include "base/memory/raw_ref.h"

class GlobalBrowserCollection;

class GlobalBrowserCollectionPlatformDelegate final
#if !BUILDFLAG(IS_ANDROID)
    : public BrowserCollectionObserver
#endif  // !BUILDFLAG(IS_ANDROID)
{
 public:
  explicit GlobalBrowserCollectionPlatformDelegate(
      GlobalBrowserCollection& parent);
  GlobalBrowserCollectionPlatformDelegate(
      const GlobalBrowserCollectionPlatformDelegate&) = delete;
  GlobalBrowserCollectionPlatformDelegate& operator=(
      const GlobalBrowserCollectionPlatformDelegate&) = delete;
#if BUILDFLAG(IS_ANDROID)
  ~GlobalBrowserCollectionPlatformDelegate();
#else
  ~GlobalBrowserCollectionPlatformDelegate() override;
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
  void OnBrowserCreated(int64_t j_browser_window_ptr);
  void OnBrowserClosed(int64_t j_browser_window_ptr);
  void OnBrowserActivated(int64_t j_browser_window_ptr);
  void OnBrowserDeactivated(int64_t j_browser_window_ptr);
#endif  // BUILDFLAG(IS_ANDROID)

 private:
#if !BUILDFLAG(IS_ANDROID)
  // BrowserCollectionObserver:
  void OnBrowserCreated(BrowserWindowInterface* browser) override;
  void OnBrowserClosed(BrowserWindowInterface* browser) override;
  void OnBrowserActivated(BrowserWindowInterface* browser) override;
  void OnBrowserDeactivated(BrowserWindowInterface* browser) override;
#else
  // Hidden behind a pimpl so this public header does not depend on
  // `internal/jni` for the typed Java delegate mirror.
  struct Impl;
  std::unique_ptr<Impl> impl_;
#endif  // !BUILDFLAG(IS_ANDROID)

  raw_ref<GlobalBrowserCollection> parent_;
};

#endif  // CHROME_BROWSER_UI_BROWSER_WINDOW_PUBLIC_GLOBAL_BROWSER_COLLECTION_PLATFORM_DELEGATE_H_
