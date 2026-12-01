// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/send_tab_to_self/model/send_tab_to_self_util.h"

#import <memory>
#import <optional>
#import <utility>

#import "base/functional/bind.h"
#import "components/autofill/core/browser/autofill_field.h"
#import "components/autofill/core/browser/form_structure.h"
#import "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#import "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#import "components/autofill/core/common/autofill_test_util.h"
#import "components/autofill/ios/browser/autofill_driver_ios.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
#import "components/send_tab_to_self/entry_point_display_reason.h"
#import "components/send_tab_to_self/page_context.h"
#import "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#import "components/send_tab_to_self/test_matchers.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/sync/model/send_tab_to_self_sync_service_factory.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace send_tab_to_self {
namespace {

using ::testing::_;
using ::testing::Eq;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

void AddUserEditedFormField(web::FakeWebState& web_state,
                            web::WebFrame* frame,
                            const GURL& form_url,
                            const url::Origin& field_origin,
                            std::u16string id_attribute,
                            std::u16string value) {
  autofill::AutofillDriverIOS* driver =
      autofill::AutofillDriverIOS::FromWebStateAndWebFrame(&web_state, frame);
  ASSERT_NE(driver, nullptr);

  auto form_structure = std::make_unique<autofill::FormStructure>(
      autofill::test::GetFormData({.fields = {{.id_attribute = id_attribute,
                                               .value = value,
                                               .origin = field_origin}},
                                   .url = form_url.spec()}));
  form_structure->field(0)->AddFieldModifier(autofill::FieldModifier::kUser);
  autofill::test_api(driver->GetAutofillManager())
      .AddSeenFormStructure(std::move(form_structure));
}

class SendTabToSelfUtilTest : public PlatformTest {
 protected:
  web::FakeWebFramesManager* ConfigureAutofillFramesManager(
      web::FakeWebState& web_state) {
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    web::FakeWebFramesManager* frames_manager_ptr = frames_manager.get();
    web_state.SetWebFramesManager(
        autofill::AutofillJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld(),
        std::move(frames_manager));
    return frames_manager_ptr;
  }

 private:
  web::WebTaskEnvironment task_environment_;
  autofill::test::AutofillUnitTestEnvironment autofill_test_environment_;
};

// Tests that the omnibox IPH requires `kOfferFeature`, unlike the entry point.
TEST_F(SendTabToSelfUtilTest, OmniboxIPHEligibility) {
  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(
      SendTabToSelfSyncServiceFactory::GetInstance(),
      base::BindOnce(&std::make_unique<StubSendTabToSelfSyncService>));
  std::unique_ptr<TestProfileIOS> profile = std::move(builder).Build();
  auto* service = static_cast<StubSendTabToSelfSyncService*>(
      SendTabToSelfSyncServiceFactory::GetForProfile(profile.get()));
  web::FakeWebState web_state;
  web_state.SetCurrentURL(GURL("https://www.example.com"));

  service->SetEntryPointDisplayReason(EntryPointDisplayReason::kOfferFeature);
  EXPECT_TRUE(IsOmniboxIPHEligible(&web_state, profile.get()));
  EXPECT_FALSE(IsOmniboxIPHEligible(nullptr, profile.get()));
  EXPECT_FALSE(IsOmniboxIPHEligible(&web_state, nullptr));
  EXPECT_FALSE(
      IsOmniboxIPHEligible(&web_state, profile->GetOffTheRecordProfile()));

  service->SetEntryPointDisplayReason(EntryPointDisplayReason::kOfferSignIn);
  EXPECT_FALSE(IsOmniboxIPHEligible(&web_state, profile.get()));
  EXPECT_TRUE(IsOmniboxEntryPointEligible(&web_state, profile.get()));

  service->SetEntryPointDisplayReason(EntryPointDisplayReason::kOfferReauth);
  EXPECT_FALSE(IsOmniboxIPHEligible(&web_state, profile.get()));
  EXPECT_TRUE(IsOmniboxEntryPointEligible(&web_state, profile.get()));

  service->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kInformNoTargetDevice);
  EXPECT_FALSE(IsOmniboxIPHEligible(&web_state, profile.get()));
  EXPECT_TRUE(IsOmniboxEntryPointEligible(&web_state, profile.get()));

  service->SetEntryPointDisplayReason(std::nullopt);
  EXPECT_FALSE(IsOmniboxIPHEligible(&web_state, profile.get()));
  EXPECT_FALSE(IsOmniboxEntryPointEligible(&web_state, profile.get()));
}

// Tests that `ExtractFormFieldsFromWebState()` returns an empty `PageContext`
// when given a null `WebState` or a `WebState` without an attached
// `AutofillClientIOS`.
TEST_F(SendTabToSelfUtilTest,
       ExtractFormFieldsFromWebState_EmptyWhenMissingWebStateOrClient) {
  const GURL kSharedUrl("https://www.example.com");
  EXPECT_THAT(
      ExtractFormFieldsFromWebState(nullptr, kSharedUrl).form_field_info.fields,
      IsEmpty());

  web::FakeWebState web_state;
  web_state.SetCurrentURL(kSharedUrl);
  EXPECT_THAT(ExtractFormFieldsFromWebState(&web_state, kSharedUrl)
                  .form_field_info.fields,
              IsEmpty());
}

// Tests that `ExtractFormFieldsFromWebState()` extracts same-origin fields
// across frames when `shared_url` matches the committed URL, filters out
// cross-origin child frame fields, and returns empty when `shared_url` differs.
TEST_F(SendTabToSelfUtilTest,
       ExtractFormFieldsFromWebState_ExtractsSameOriginAndEnforcesSharedUrl) {
  const GURL kMainUrl("https://www.example.com/form");
  const GURL kOtherSameOriginUrl("https://www.example.com/other");
  const GURL kCrossOriginUrl("https://www.other.com/embed");
  const url::Origin kMainOrigin = url::Origin::Create(kMainUrl);
  const url::Origin kCrossOrigin = url::Origin::Create(kCrossOriginUrl);

  web::FakeWebState web_state;
  web_state.SetCurrentURL(kMainUrl);
  web::FakeWebFramesManager* frames_manager =
      ConfigureAutofillFramesManager(web_state);
  autofill::TestAutofillClientIOS autofill_client(&web_state, /*bridge=*/nil);
  autofill_client.set_last_committed_primary_main_frame_url(kMainUrl);

  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(kMainOrigin);
  web::WebFrame* main_frame_ptr = main_frame.get();
  frames_manager->AddWebFrame(std::move(main_frame));

  auto same_origin_child = web::FakeWebFrame::CreateChildWebFrame(kMainOrigin);
  web::WebFrame* same_origin_child_ptr = same_origin_child.get();
  frames_manager->AddWebFrame(std::move(same_origin_child));

  auto cross_origin_child =
      web::FakeWebFrame::Create(web::kChildFakeFrameId2,
                                /*is_main_frame=*/false, kCrossOrigin);
  web::WebFrame* cross_origin_child_ptr = cross_origin_child.get();
  frames_manager->AddWebFrame(std::move(cross_origin_child));

  AddUserEditedFormField(web_state, main_frame_ptr, kMainUrl, kMainOrigin,
                         u"main_field", u"main_value");
  AddUserEditedFormField(web_state, same_origin_child_ptr, kMainUrl,
                         kMainOrigin, u"child_field", u"child_value");
  AddUserEditedFormField(web_state, cross_origin_child_ptr, kCrossOriginUrl,
                         kCrossOrigin, u"cross_field", u"cross_value");

  PageContext extracted = ExtractFormFieldsFromWebState(&web_state, kMainUrl);
  EXPECT_THAT(extracted.form_field_info.fields,
              UnorderedElementsAre(MatchesFormField(Eq(u"main_field"), _, _,
                                                    Eq(u"main_value"), _, _),
                                   MatchesFormField(Eq(u"child_field"), _, _,
                                                    Eq(u"child_value"), _, _)));

  // Calling the helper directly with a mismatched URL must return empty.
  EXPECT_THAT(ExtractFormFieldsFromWebState(&web_state, kOtherSameOriginUrl)
                  .form_field_info.fields,
              IsEmpty());
  EXPECT_THAT(ExtractFormFieldsFromWebState(&web_state, kCrossOriginUrl)
                  .form_field_info.fields,
              IsEmpty());
}

}  // namespace
}  // namespace send_tab_to_self
