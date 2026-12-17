// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/site_isolation/aw_password_site_isolation_observer.h"

#include <memory>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/metrics/histogram_functions.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/content/browser/content_autofill_driver.h"
#include "components/autofill/content/browser/renderer_forms_from_browser_form.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/site_isolation/site_isolation_policy.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace android_webview {

namespace {

bool IsNonEmptyPasswordField(const autofill::FormFieldData& field) {
  return field.IsPasswordInputElement() &&
         (!field.value().empty() || !field.user_input().empty());
}

content::RenderFrameHost& GetRenderFrameHost(
    autofill::AutofillManager& manager) {
  return *static_cast<autofill::ContentAutofillDriver&>(manager.driver())
              .render_frame_host();
}

void IsolateOrigin(const content::RenderFrameHost& rfh,
                   const url::Origin& origin) {
  if (origin.opaque()) {
    return;
  }

  content::SiteInstance::StartIsolatingSite(
      rfh.GetSiteInstance()->GetBrowserContext(), origin.GetURL(),
      content::ChildProcessSecurityPolicy::IsolatedOriginSource::
          USER_TRIGGERED);
}

}  // namespace

// static
void AwPasswordSiteIsolationObserver::MaybeCreateForWebContents(
    content::WebContents* web_contents) {
  CHECK(web_contents);
  // TODO(crbug.com/580955938): Pass
  // `web_contents->GetBrowserContext()->UniqueToken()` to
  // `IsIsolationForPasswordSitesEnabled()` once per-BrowserContext partial site
  // isolation lands.
  if (!autofill::ContentAutofillClient::FromWebContents(web_contents) ||
      !site_isolation::SiteIsolationPolicy::
          IsIsolationForPasswordSitesEnabled()) {
    return;
  }

  CreateForWebContents(web_contents);
}

AwPasswordSiteIsolationObserver::AwPasswordSiteIsolationObserver(
    content::WebContents* web_contents)
    : content::WebContentsUserData<AwPasswordSiteIsolationObserver>(
          *web_contents) {
  autofill_managers_observation_.Observe(
      autofill::ContentAutofillClient::FromWebContents(web_contents),
      autofill::ScopedAutofillManagersObservation::InitializationPolicy::
          kObservePreexistingManagers);
}

AwPasswordSiteIsolationObserver::~AwPasswordSiteIsolationObserver() = default;

void AwPasswordSiteIsolationObserver::OnAfterTextFieldValueChanged(
    autofill::AutofillManager& manager,
    autofill::FormGlobalId form_id,
    autofill::FieldGlobalId field_id) {
  content::RenderFrameHost& rfh = GetRenderFrameHost(manager);

  if (!rfh.IsActive()) {
    return;
  }

  const autofill::AutofillField* field =
      manager.FindFormAndField(form_id, field_id).autofill_field;
  if (!field || !IsNonEmptyPasswordField(*field)) {
    return;
  }

  IsolateOrigin(rfh, field->origin());
}

void AwPasswordSiteIsolationObserver::OnAfterDidAutofillForm(
    autofill::AutofillManager& manager,
    autofill::FormGlobalId form_id) {
  content::RenderFrameHost& rfh = GetRenderFrameHost(manager);

  if (!rfh.IsActive()) {
    return;
  }

  const autofill::FormStructure* form = manager.FindCachedFormById(form_id);
  if (!form) {
    return;
  }

  for (const std::unique_ptr<autofill::AutofillField>& field : form->fields()) {
    if (IsNonEmptyPasswordField(*field)) {
      IsolateOrigin(rfh, field->origin());
    }
  }
}

void AwPasswordSiteIsolationObserver::OnBeforeFormSubmitted(
    autofill::AutofillManager& manager,
    const autofill::FormData& form) {
  // Deliberately skip checking if the frame is active because the frame being
  // submitted might already be in the back-forward cache.
  content::RenderFrameHost& rfh = GetRenderFrameHost(manager);

  base::flat_set<content::RenderFrameHost*> password_rfhs;

  for (const autofill::FormFieldData& field : form.fields()) {
    if (!IsNonEmptyPasswordField(field) || field.origin().opaque() ||
        !field.origin().GetURL().SchemeIsHTTPOrHTTPS()) {
      continue;
    }
    IsolateOrigin(rfh, field.origin());
    if (content::RenderFrameHost* password_rfh =
            autofill::FindRenderFrameHostByToken(GetWebContents(),
                                                 field.host_frame())) {
      password_rfhs.insert(password_rfh);
    }
  }

  for (content::RenderFrameHost* password_rfh : password_rfhs) {
    base::UmaHistogramBoolean(
        "SiteIsolation.IsPasswordFormSubmittedInDedicatedProcess",
        password_rfh->GetSiteInstance()->RequiresDedicatedProcess());
  }
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(AwPasswordSiteIsolationObserver);

}  // namespace android_webview
