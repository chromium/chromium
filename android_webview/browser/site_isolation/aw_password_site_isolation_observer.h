// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_SITE_ISOLATION_AW_PASSWORD_SITE_ISOLATION_OBSERVER_H_
#define ANDROID_WEBVIEW_BROWSER_SITE_ISOLATION_AW_PASSWORD_SITE_ISOLATION_OBSERVER_H_

#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/foundations/scoped_autofill_managers_observation.h"
#include "components/autofill/core/common/unique_ids.h"
#include "content/public/browser/web_contents_user_data.h"

namespace autofill {
class FormData;
}  // namespace autofill

namespace content {
class WebContents;
}  // namespace content

namespace android_webview {

// An observer class which uses //components/android_autofill's AutofillManager
// observer to dynamically isolate sites when a user enters, autofills or
// submits a password in WebView
class AwPasswordSiteIsolationObserver final
    : public content::WebContentsUserData<AwPasswordSiteIsolationObserver>,
      public autofill::AutofillManager::Observer {
 public:
  // Creates an observer for the non-null `web_contents` if
  // `SiteIsolationPolicy::IsIsolationForPasswordSitesEnabled()` is true and a
  // `ContentAutofillClient` is attached. `CreateForWebContents()` should never
  // be called directly.
  static void MaybeCreateForWebContents(content::WebContents* web_contents);

  AwPasswordSiteIsolationObserver(const AwPasswordSiteIsolationObserver&) =
      delete;
  AwPasswordSiteIsolationObserver& operator=(
      const AwPasswordSiteIsolationObserver&) = delete;
  ~AwPasswordSiteIsolationObserver() override;

 private:
  friend content::WebContentsUserData<AwPasswordSiteIsolationObserver>;

  explicit AwPasswordSiteIsolationObserver(content::WebContents* web_contents);

  // autofill::AutofillManager::Observer:
  void OnAfterTextFieldValueChanged(autofill::AutofillManager& manager,
                                    autofill::FormGlobalId form_id,
                                    autofill::FieldGlobalId field_id) override;
  void OnAfterDidAutofillForm(autofill::AutofillManager& manager,
                              autofill::FormGlobalId form_id) override;
  void OnBeforeFormSubmitted(autofill::AutofillManager& manager,
                             const autofill::FormData& form) override;

  autofill::ScopedAutofillManagersObservation autofill_managers_observation_{
      this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_SITE_ISOLATION_AW_PASSWORD_SITE_ISOLATION_OBSERVER_H_
