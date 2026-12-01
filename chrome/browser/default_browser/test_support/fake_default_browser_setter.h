// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DEFAULT_BROWSER_TEST_SUPPORT_FAKE_DEFAULT_BROWSER_SETTER_H_
#define CHROME_BROWSER_DEFAULT_BROWSER_TEST_SUPPORT_FAKE_DEFAULT_BROWSER_SETTER_H_

#include "base/memory/weak_ptr.h"
#include "chrome/browser/default_browser/default_browser_setter.h"

namespace default_browser {

class FakeDefaultBrowserSetter : public DefaultBrowserSetter {
 public:
  explicit FakeDefaultBrowserSetter(
      DefaultBrowserState state = DefaultBrowserState::IS_DEFAULT,
      DefaultBrowserSetterType type =
          DefaultBrowserSetterType::kShellIntegration);

  DefaultBrowserSetterType GetType() const override;
  void Execute(DefaultBrowserSetterCompletionCallback on_complete,
               const ExecuteParams& params) override;

 private:
  const DefaultBrowserState state_;
  const DefaultBrowserSetterType type_;
};

// Holds on to its completion callback so tests decide when it finishes.
class DeferredDefaultBrowserSetter : public DefaultBrowserSetter {
 public:
  explicit DeferredDefaultBrowserSetter(
      DefaultBrowserSetterType type =
          DefaultBrowserSetterType::kShellIntegration);
  ~DeferredDefaultBrowserSetter() override;

  DefaultBrowserSetterType GetType() const override;
  void Execute(DefaultBrowserSetterCompletionCallback on_complete,
               const ExecuteParams& params) override;

  void Complete(DefaultBrowserState state);
  base::WeakPtr<DeferredDefaultBrowserSetter> GetWeakPtr();

 private:
  const DefaultBrowserSetterType type_;
  DefaultBrowserSetterCompletionCallback on_complete_;
  base::WeakPtrFactory<DeferredDefaultBrowserSetter> weak_ptr_factory_{this};
};

}  // namespace default_browser

#endif  // CHROME_BROWSER_DEFAULT_BROWSER_TEST_SUPPORT_FAKE_DEFAULT_BROWSER_SETTER_H_
