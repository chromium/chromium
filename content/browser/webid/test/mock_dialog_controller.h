// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_WEBID_TEST_MOCK_DIALOG_CONTROLLER_H_
#define CONTENT_BROWSER_WEBID_TEST_MOCK_DIALOG_CONTROLLER_H_

#include "base/memory/scoped_refptr.h"
#include "content/public/browser/webid/dialog_controller.h"
#include "content/public/browser/webid/identity_credential_source.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "url/origin.h"

namespace content::webid {

class MockDialogController : public DialogController {
 public:
  MockDialogController();

  ~MockDialogController() override;

  MockDialogController(const MockDialogController&) = delete;
  MockDialogController& operator=(const MockDialogController&) = delete;

  MOCK_METHOD(bool,
              ShowLoading,
              (const RelyingPartyData&,
               const std::string&,
               blink::mojom::RpContext rp_context,
               blink::mojom::RpMode rp_mode),
              (override));
  MOCK_METHOD(bool,
              ShowAccounts,
              (const RelyingPartyData&,
               std::vector<IdentityProviderDataPtr>,
               std::vector<IdentityRequestAccountPtr>,
               std::vector<IdentityRequestAccountPtr>,
               blink::mojom::RpMode,
               bool),
              (override));
  MOCK_METHOD(void, DestructorCalled, ());
  MOCK_METHOD(bool,
              ShowAutoReauthn,
              (const RelyingPartyData&,
               IdentityProviderDataPtr,
               IdentityRequestAccountPtr,
               blink::mojom::RpMode),
              (override));
  MOCK_METHOD(bool,
              ShowIdpLoginPrompt,
              (const RelyingPartyData&,
               IdentityProviderDataPtr,
               std::vector<IdentityRequestAccountPtr>,
               blink::mojom::RpMode),
              (override));
  MOCK_METHOD(bool,
              ShowError,
              (const RelyingPartyData&,
               IdentityProviderDataPtr,
               std::optional<IdentityCredentialTokenError>,
               blink::mojom::RpMode),
              (override));
  MOCK_METHOD(bool,
              ShowNativeAppUi,
              (const NativeAppRequestOptions&),
              (override));
  MOCK_METHOD(WebContents*,
              OpenPopup,
              (const IdpPopup&, blink::mojom::RpMode rp_mode),
              (override));
  MOCK_METHOD(void, ClosePopup, (), (override));
  MOCK_METHOD(WebContents*, GetRpWebContents, (), (override));
  MOCK_METHOD(void, NotifyAutofillSourceReadyForTesting, (), (override));

  // Request the IdP Registration permission.
  MOCK_METHOD(void,
              RequestIdPRegistrationPermision,
              (const url::Origin&, base::OnceCallback<void(bool accepted)>),
              (override));
};

}  // namespace content::webid

#endif  // CONTENT_BROWSER_WEBID_TEST_MOCK_DIALOG_CONTROLLER_H_
