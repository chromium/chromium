// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/autofill/ios/browser/autofill_client_ios.h"

#import "base/check.h"
#import "base/check_deref.h"
#import "base/containers/flat_set.h"
#import "base/feature_list.h"
#import "base/memory/weak_ptr.h"
#import "base/no_destructor.h"
#import "components/autofill/ios/browser/autofill_driver_ios.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/common/features.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/web_state_user_data.h"
#import "url/origin.h"

namespace autofill {
namespace {

// Helper class that allow attaching an AutofillClientIOS with a WebState.
//
// This is a temporary solution to progressively migrate from to a state where
// AutofillClientIOS is a WebStateUserData. See https://crbug.com/441444002 for
// details.
class AutofillClientIOSHandle
    : public web::WebStateUserData<AutofillClientIOSHandle> {
 public:
  ~AutofillClientIOSHandle() override {}

  AutofillClientIOS* client() { return client_.get(); }

 private:
  friend class web::WebStateUserData<AutofillClientIOSHandle>;
  AutofillClientIOSHandle(web::WebState* web_state, AutofillClientIOS* client)
      : client_(client ? client->AsWeakPtr() : nullptr) {}

  base::WeakPtr<AutofillClientIOS> client_;
};

}  // namespace

// static
AutofillClientIOS* AutofillClientIOS::FromWebState(web::WebState* web_state) {
  if (auto* handle = AutofillClientIOSHandle::FromWebState(web_state)) {
    return handle->client();
  }

  return nullptr;
}

AutofillClientIOS::AutofillClientIOS(web::WebState* web_state,
                                     id<AutofillDriverIOSBridge> bridge)
    : web_state_(web_state->GetWeakPtr()),
      autofill_driver_factory_(this, bridge) {
  CHECK(!FromWebState(web_state_.get()));
  AutofillClientIOSHandle::CreateForWebState(web_state, this);
}

AutofillClientIOS::~AutofillClientIOS() {
  // Some instances may outlive the WebState, so unregister if needed.
  if (web::WebState* web_state = web_state_.get()) {
    AutofillClientIOSHandle::RemoveFromWebState(web_state);
  }
}

AutofillDriverIOSFactory& AutofillClientIOS::GetAutofillDriverFactory() {
  return autofill_driver_factory_;
}

std::u16string_view AutofillClientIOS::GetPageTitle() const {
  CHECK(web_state());
  return web_state()->GetTitle();
}

url::Origin AutofillClientIOS::GetLastCommittedPrimaryMainFrameOrigin() const {
  if (!base::FeatureList::IsEnabled(kAutofillUseMainFrameSecurityOriginIos)) {
    return url::Origin::Create(GetLastCommittedPrimaryMainFrameURL());
  }
  CHECK(web_state());
  web::WebFramesManager& frames_manager =
      CHECK_DEREF(AutofillJavaScriptFeature::GetInstance()->GetWebFramesManager(
          web_state()));
  web::WebFrame* main_frame = frames_manager.GetMainWebFrame();
  return main_frame ? main_frame->GetSecurityOrigin() : url::Origin();
}

AutofillManager* AutofillClientIOS::GetAutofillManagerForPrimaryMainFrame() {
  if (AutofillDriverIOS* driver =
          GetAutofillDriverFactory().DriverForMainFrame()) {
    return &driver->GetAutofillManager();
  }
  return nullptr;
}

base::WeakPtr<AutofillClientIOS> AutofillClientIOS::AsWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

}  // namespace autofill
