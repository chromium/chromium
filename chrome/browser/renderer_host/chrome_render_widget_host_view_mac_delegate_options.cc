// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/renderer_host/chrome_render_widget_host_view_mac_delegate_options.h"

#include "base/check.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"

namespace {

class DelegateOptionsHolder
    : public content::WebContentsUserData<DelegateOptionsHolder> {
 public:
  ~DelegateOptionsHolder() override = default;

  ChromeRenderWidgetHostViewMacDelegateOptions options() const {
    return options_;
  }
  void set_options(ChromeRenderWidgetHostViewMacDelegateOptions options) {
    options_ = options;
  }

 private:
  explicit DelegateOptionsHolder(content::WebContents* web_contents)
      : content::WebContentsUserData<DelegateOptionsHolder>(*web_contents) {}
  friend class content::WebContentsUserData<DelegateOptionsHolder>;

  ChromeRenderWidgetHostViewMacDelegateOptions options_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(DelegateOptionsHolder);

}  // namespace

// static
void ChromeRenderWidgetHostViewMacDelegateOptions::Set(
    content::WebContents* web_contents,
    ChromeRenderWidgetHostViewMacDelegateOptions options) {
  CHECK(web_contents);
  if (options == ChromeRenderWidgetHostViewMacDelegateOptions{}) {
    web_contents->RemoveUserData(DelegateOptionsHolder::UserDataKey());
    return;
  }
  DelegateOptionsHolder::GetOrCreateForWebContents(web_contents)
      ->set_options(options);
}

// static
ChromeRenderWidgetHostViewMacDelegateOptions
ChromeRenderWidgetHostViewMacDelegateOptions::Get(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return ChromeRenderWidgetHostViewMacDelegateOptions{};
  }
  const auto* existing = DelegateOptionsHolder::FromWebContents(web_contents);
  return existing ? existing->options()
                  : ChromeRenderWidgetHostViewMacDelegateOptions{};
}
