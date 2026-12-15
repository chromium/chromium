// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/autofill/ios/browser/autofill_driver_ios.h"

#import <array>
#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <vector>

#import "base/feature_list.h"
#import "base/metrics/field_trial.h"
#import "base/test/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/mock_callback.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "base/time/time.h"
#import "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#import "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#import "components/autofill/core/browser/test_utils/autofill_test_util.h"
#import "components/autofill/core/common/aliases.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/autofill/core/common/autofill_test_util.h"
#import "components/autofill/core/common/form_data.h"
#import "components/autofill/core/common/form_field_data.h"
#import "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_driver_ios_bridge.h"
#import "components/autofill/ios/browser/autofill_driver_ios_factory.h"
#import "components/autofill/ios/browser/autofill_driver_ios_factory_test_api.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
#import "components/autofill/ios/browser/test_autofill_manager_injector.h"
#import "components/autofill/ios/common/features.h"
#import "components/autofill/ios/form_util/child_frame_registrar.h"
#import "components/translate/core/common/language_detection_details.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_test.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "ui/gfx/geometry/rect.h"

// AutofillDriverIosBridge used for testing. Provides a simple implementation of
// the methods that are used during testing, e.g. call the completion block upon
// calling -fetchFormsFiltered.
@interface FakeAutofillDriverIOSBridge : NSObject <AutofillDriverIOSBridge>

- (instancetype)init;
- (void)setForms:(std::vector<autofill::FormData>)forms;
- (void)setFetchFormsCompletionHandler:
    (base::RepeatingCallback<void(FormFetchCompletion)>)handler;
- (const std::string&)lastScrolledFrameId;
- (const std::string&)lastFilledFrameId;
@property(nonatomic, assign) autofill::FieldRendererId lastScrolledField;
@property(nonatomic, assign) int formsSeenRunCount;
@property(nonatomic, assign) autofill::FieldRendererId lastFilledField;
@property(nonatomic, assign) std::u16string lastFilledValue;
@property(nonatomic, assign)
    autofill::mojom::FieldActionType lastFilledActionType;
@property(nonatomic, assign) int fillSpecificFormFieldRunCount;

@end

@implementation FakeAutofillDriverIOSBridge {
  std::vector<autofill::FormData> _forms;
  base::RepeatingCallback<void(FormFetchCompletion)> _fetchHandler;
  std::string _lastScrolledFrameId;
  std::string _lastFilledFrameId;
}

- (instancetype)init {
  if ((self = [super init])) {
    _forms = {};
    _formsSeenRunCount = 0;
    _fillSpecificFormFieldRunCount = 0;
  }
  return self;
}

- (void)setForms:(std::vector<autofill::FormData>)forms {
  _forms = std::move(forms);
}

- (void)setFetchFormsCompletionHandler:
    (base::RepeatingCallback<void(FormFetchCompletion)>)handler {
  _fetchHandler = std::move(handler);
}

- (void)fillData:(const std::vector<autofill::FormFieldData::FillData>&)fields
           inFrame:(web::WebFrame*)frame
    withActionType:(autofill::mojom::FormActionType)actionType {
}
- (void)fillSpecificFormField:(const autofill::FieldRendererId&)field
                    withValue:(const std::u16string)value
                   actionType:(autofill::mojom::FieldActionType)actionType
                      inFrame:(web::WebFrame*)frame {
  _lastFilledField = field;
  _lastFilledValue = value;
  _lastFilledActionType = actionType;
  _lastFilledFrameId = frame ? frame->GetFrameId() : "";
  _fillSpecificFormFieldRunCount++;
}
- (void)handleParsedForms:
            (const std::vector<raw_ref<const autofill::FormStructure>>&)forms
                  inFrame:(web::WebFrame*)frame {
}
- (void)fillFormDataPredictions:
            (const std::vector<autofill::FormDataPredictions>&)forms
                        inFrame:(web::WebFrame*)frame {
}
- (void)scanFormsInWebState:(web::WebState*)webState
                    inFrame:(web::WebFrame*)webFrame {
}
- (void)notifyFormsSeen:(std::vector<autofill::FormData>)updatedForms
                inFrame:(web::WebFrame*)frame {
  _formsSeenRunCount++;
}
- (void)scrollFieldIntoView:(const autofill::FieldRendererId&)field
                    inFrame:(web::WebFrame*)frame {
  _lastScrolledField = field;
  _lastScrolledFrameId = frame ? frame->GetFrameId() : "";
}
- (const std::string&)lastScrolledFrameId {
  return _lastScrolledFrameId;
}
- (const std::string&)lastFilledFrameId {
  return _lastFilledFrameId;
}
- (void)fetchFormsFiltered:(std::optional<std::u16string>)formNameFilter
                   inFrame:(web::WebFrame*)frame
         completionHandler:(FormFetchCompletion)completionHandler {
  if (_fetchHandler) {
    _fetchHandler.Run(std::move(completionHandler));
  } else {
    std::move(completionHandler).Run(_forms);
  }
}

@end

namespace autofill {

namespace {

using testing::_;
using testing::Eq;
using testing::Optional;
using testing::Property;
using testing::UnorderedElementsAre;

class MockAutofillManager : public BrowserAutofillManager {
 public:
  explicit MockAutofillManager(AutofillDriverIOS* driver)
      : BrowserAutofillManager(driver) {}
  MOCK_METHOD(void,
              OnAskForValuesToFill,
              (const FormData& form,
               const FieldGlobalId& field_id,
               const gfx::Rect& caret_bounds,
               AutofillSuggestionTriggerSource trigger_source,
               std::optional<PasswordSuggestionRequest> password_request,
               AutofillManager::RendererEventPassKey pass_key),
              (override));
  MOCK_METHOD(void,
              OnFormSubmitted,
              (const FormData& form,
               mojom::SubmissionSource source,
               AutofillManager::RendererEventPassKey pass_key),
              (override));
};

// Origin of the frames used in tests.
constexpr char kTestFrameOrigin[] = "https://example.com";
// ID of a frame that is never registered in the frames manager.
constexpr char kUnregisteredFrameId[] = "22222222222222222222222222222222";
// IDs of the frames nested in the iframe.
constexpr char kNestedIframe1Id[] = "33333333333333333333333333333333";
constexpr char kNestedIframe2Id[] = "44444444444444444444444444444444";
// ID of an iframe that is in another form than the iframe.
constexpr char kOtherIframeId[] = "55555555555555555555555555555555";
// IDs of a chain of frames nested in the first nested iframe.
constexpr auto kDeeperIframeIds = std::to_array<std::string_view>(
    {"66666666666666666666666666666666", "77777777777777777777777777777777",
     "88888888888888888888888888888888", "99999999999999999999999999999999"});
// Name of the form looked up by `FetchFormsFilteredByName`.
constexpr char16_t kTestFormName[] = u"form";

// Scopes an inactive field trial that enables
// `kAutofillSubmissionDetectionIframesIos`, so that tests can check whether
// `base::FeatureList::IsEnabled()` activated the trial.
class ScopedIframesSubmissionFieldTrial {
 public:
  static constexpr std::string_view kTrialName =
      "AutofillSubmissionDetectionIframesIos";

  ScopedIframesSubmissionFieldTrial() {
    // `InitWithEmptyFeatureAndFieldTrialLists()` backs up the global
    // `FieldTrialList`, which `InitWithFeatureList()` alone doesn't, so that
    // the trial doesn't leak into other tests. It also starts with an empty
    // list, so that `CreateFieldTrial()` can't collide with an existing trial.
    isolated_trial_scope_.InitWithEmptyFeatureAndFieldTrialLists();
    base::FieldTrial* trial =
        base::FieldTrialList::CreateFieldTrial(kTrialName, "Enabled");
    auto feature_list = std::make_unique<base::FeatureList>();
    // `kAutofillFixXhrForXframe` makes each frame keep the last interacted
    // form of its own fields, which the tests rely on.
    feature_list->InitFromCommandLine(kAutofillFixXhrForXframe.name,
                                      /*disable_features=*/"");
    feature_list->RegisterFieldTrialOverride(
        kAutofillSubmissionDetectionIframesIos.name,
        base::FeatureList::OVERRIDE_ENABLE_FEATURE, trial);
    scoped_feature_list_.InitWithFeatureList(std::move(feature_list));
  }

  bool IsActive() const {
    return base::FieldTrialList::IsTrialActive(kTrialName);
  }

 private:
  base::test::ScopedFeatureList isolated_trial_scope_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

class AutofillDriverIOSTest : public web::WebTest {
 protected:
  void SetUp() override {
    web::WebTest::SetUp();

    OverrideJavaScriptFeatures(
        {autofill::AutofillJavaScriptFeature::GetInstance()});

    GURL url(kTestFrameOrigin);
    web_state_.SetCurrentURL(url);
    web_state_.SetBrowserState(GetBrowserState());
    web_state_.SetContentIsHTML(true);

    // Define frames managers for both content worlds so that the
    // `ChildFrameRegistrar` below can be created.
    for (auto content_world : {web::ContentWorld::kIsolatedWorld,
                               web::ContentWorld::kPageContentWorld}) {
      auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
      web_state_.SetWebFramesManager(content_world, std::move(frames_manager));
    }

    web_frames_manager_ = static_cast<web::FakeWebFramesManager*>(
        web_state_.GetWebFramesManager(AutofillJavaScriptFeature::GetInstance()
                                           ->GetSupportedContentWorld()));

    web::WebFrame* main_frame = CreateFrame(url, /*main_frame=*/true);
    web::WebFrame* iframe = CreateFrame(url, /*main_frame=*/false);

    // Create the main Autofill classes.
    test_bridge_ = [[FakeAutofillDriverIOSBridge alloc] init];
    autofill_client_ =
        std::make_unique<TestAutofillClientIOS>(&web_state_, test_bridge_);
    autofill_manager_injector_ = std::make_unique<
        TestAutofillManagerInjectorIOS<testing::NiceMock<MockAutofillManager>>>(
        &web_state_);
    main_frame_driver_ =
        AutofillDriverIOS::FromWebStateAndWebFrame(&web_state_, main_frame);
    iframe_driver_ =
        AutofillDriverIOS::FromWebStateAndWebFrame(&web_state_, iframe);

    ASSERT_TRUE(main_frame_driver_ && main_frame_driver_->GetFrameToken());
    ASSERT_TRUE(iframe_driver_ && iframe_driver_->GetFrameToken());
    ASSERT_NE(iframe_driver_->GetFrameToken(),
              main_frame_driver_->GetFrameToken());

    // Register the remote-local frame token mapping for the iframe driver so
    // that the main frame driver can accurately set itself as a parent of the
    // iframe driver.
    registrar()->RegisterMapping(GetRemoteFrameToken(iframe_driver_),
                                 iframe_driver_->GetFrameToken());
  }

  AutofillDriverIOS* main_frame_driver() { return main_frame_driver_; }
  MockAutofillManager* main_frame_manager() {
    return autofill_manager_injector_->GetForMainFrame();
  }
  AutofillDriverIOS* iframe_driver() { return iframe_driver_; }
  FakeAutofillDriverIOSBridge* bridge() { return test_bridge_; }

  // Returns the driver of `frame`, which isn't registered in the frames
  // manager, so that the driver's `web_frame()` is null, as it is once the
  // driver's frame is gone.
  AutofillDriverIOS* DriverForUnregisteredFrame(web::WebFrame* frame) {
    return test_api(autofill_client_->GetAutofillDriverFactory())
        .DriverForFrame(frame);
  }

  FormData MakeForm(bool main_frame) {
    FormGlobalId form_id{main_frame ? main_frame_driver()->GetFrameToken()
                                    : iframe_driver()->GetFrameToken(),
                         test::MakeFormRendererId()};
    FormData form;
    form.set_renderer_id(form_id.renderer_id);
    form.set_host_frame(form_id.frame_token);

    // Add a field to the form to make it non-trivial.
    FormFieldData field = test::GetFormFieldData({});
    field.set_host_form_id(form.renderer_id());
    field.set_host_frame(form.host_frame());
    field.set_value(main_frame ? u"Main frame field" : u"Iframe field");
    form.set_fields({std::move(field)});

    if (main_frame) {
      std::vector<FrameTokenWithPredecessor> child_frames(1);
      child_frames.back().token = GetRemoteFrameToken(iframe_driver());
      form.set_child_frames(std::move(child_frames));
    }
    return form;
  }

  // Returns the driver of a new child frame with ID `frame_id`. Registers the
  // frame's remote-local frame token mapping so that the driver of the
  // frame's parent can set itself as the parent of the returned driver.
  AutofillDriverIOS* CreateIframeDriver(const std::string& frame_id) {
    std::unique_ptr<web::FakeWebFrame> frame = web::FakeWebFrame::Create(
        frame_id, /*is_main_frame=*/false, GURL(kTestFrameOrigin));
    frame->set_browser_state(GetBrowserState());
    web::WebFrame* frame_ptr = frame.get();
    web_frames_manager_->AddWebFrame(std::move(frame));
    AutofillDriverIOS* driver =
        AutofillDriverIOS::FromWebStateAndWebFrame(&web_state_, frame_ptr);
    registrar()->RegisterMapping(GetRemoteFrameToken(driver),
                                 driver->GetFrameToken());
    return driver;
  }

  // Returns a form with one field in the frame of `driver`, whose child frames
  // are the frames of `child_frame_drivers`.
  FormData MakeFormInFrame(
      const AutofillDriverIOS& driver,
      const std::vector<AutofillDriverIOS*>& child_frame_drivers = {}) {
    FormData form = test::GetFormData(
        {.fields = {{}}, .host_frame = driver.GetFrameToken()});
    std::vector<FrameTokenWithPredecessor> child_frames;
    for (AutofillDriverIOS* child_frame_driver : child_frame_drivers) {
      child_frames.emplace_back().token =
          GetRemoteFrameToken(child_frame_driver);
    }
    form.set_child_frames(std::move(child_frames));
    return form;
  }

  web::FakeWebState& web_state() { return web_state_; }
  AutofillDriverIOSFactory& driver_factory() {
    return autofill_client_->GetAutofillDriverFactory();
  }

  // Directly notifies the driver factory of `WebFrameBecameUnavailable()` for
  // `frame_id`, bypassing `FakeWebFramesManager`'s observer list so tests can
  // exercise re-entrant teardown.
  void NotifyWebFrameBecameUnavailable(const std::string& frame_id) {
    static_cast<web::WebFramesManager::Observer&>(driver_factory())
        .WebFrameBecameUnavailable(web_frames_manager_, frame_id,
                                   /*removing_all_frames=*/false);
  }

  // Removes the frame of `driver` from the frames manager, which makes the
  // driver factory delete the driver. Resets `driver` first so that it doesn't
  // dangle.
  void RemoveFrame(raw_ptr<AutofillDriverIOS>& driver) {
    const std::string frame_id = driver->web_frame()->GetFrameId();
    driver = nullptr;
    web_frames_manager_->RemoveWebFrame(frame_id);
  }

  void RemoveMainFrame() { RemoveFrame(main_frame_driver_); }
  void RemoveIframe() { RemoveFrame(iframe_driver_); }

  // Removes the frame with `frame_id` from the frames manager, which makes the
  // driver factory delete the frame's driver.
  void RemoveFrameWithId(const std::string& frame_id) {
    web_frames_manager_->RemoveWebFrame(frame_id);
  }

  // Removes all frames at once from the frames manager, which makes the driver
  // factory delete all drivers. Resets the drivers first so that they don't
  // dangle.
  void RemoveAllFrames() {
    main_frame_driver_ = nullptr;
    iframe_driver_ = nullptr;
    web_frames_manager_->RemoveAllWebFrames();
  }

 private:
  web::WebFrame* CreateFrame(GURL url, bool main_frame) {
    auto frame = main_frame ? web::FakeWebFrame::CreateMainWebFrame(url)
                            : web::FakeWebFrame::CreateChildWebFrame(url);
    frame->set_browser_state(GetBrowserState());
    web::WebFrame* frame_ptr = frame.get();
    web_frames_manager_->AddWebFrame(std::move(frame));
    return frame_ptr;
  }

  autofill::ChildFrameRegistrar* registrar() {
    return autofill::ChildFrameRegistrar::GetOrCreateForWebState(&web_state_);
  }

  RemoteFrameToken GetRemoteFrameToken(AutofillDriver* driver) {
    return RemoteFrameToken(driver->GetFrameToken().value());
  }

  test::AutofillUnitTestEnvironment autofill_test_environment_;
  web::FakeWebState web_state_;
  raw_ptr<web::FakeWebFramesManager> web_frames_manager_ = nullptr;
  FakeAutofillDriverIOSBridge* test_bridge_ = nullptr;
  std::unique_ptr<TestAutofillClientIOS> autofill_client_;
  std::unique_ptr<
      TestAutofillManagerInjectorIOS<testing::NiceMock<MockAutofillManager>>>
      autofill_manager_injector_;
  raw_ptr<AutofillDriverIOS> main_frame_driver_ = nullptr;
  raw_ptr<AutofillDriverIOS> iframe_driver_ = nullptr;
};

// Test when ExtractFormWithField() is called and where the form is found.
TEST_F(AutofillDriverIOSTest, ExtractFormWithField_FormFound) {
  FormData iframe_form = MakeForm(/*main_frame=*/false);
  FormData main_frame_form = MakeForm(/*main_frame=*/true);

  // Notify the drivers of seeing these forms so that the router can register
  // them along with their frame.
  main_frame_driver()->FormsSeen({main_frame_form}, /*removed_forms=*/{});
  iframe_driver()->FormsSeen({iframe_form}, /*removed_forms=*/{});
  ASSERT_EQ(iframe_driver()->GetParent(), main_frame_driver());

  // Update the value of the fields in both forms to check the result of the
  // extraction later.
  auto update_form = [](FormData& form) {
    std::vector<FormFieldData> fields = form.ExtractFields();
    fields.back().set_value(fields.back().value() + u" extracted");
    form.set_fields(std::move(fields));
  };
  update_form(main_frame_form);
  update_form(iframe_form);

  // Setup the forms that the bridge should return upon calling
  // fetchFormsFiltered(). Those should be the two forms created above.
  std::vector<FormData> bridge_result{iframe_form, main_frame_form};
  [bridge() setForms:(bridge_result)];

  base::MockCallback<
      base::OnceCallback<void(AutofillDriver*, const std::optional<FormData>&)>>
      final_callback;
  // The callback must be called with the result of the extraction operation,
  // this should be the browser form containing the iframe form, with the
  // updated version of the iframe form.
  EXPECT_CALL(
      final_callback,
      Run(main_frame_driver(),
          Optional(
              AllOf(Property(&FormData::global_id, main_frame_form.global_id()),
                    Property(&FormData::fields,
                             ElementsAre(Property(&FormFieldData::value,
                                                  u"Iframe field extracted"),
                                         Property(&FormFieldData::value,
                                                  u"Main frame field")))))));
  main_frame_driver()->ExtractFormWithField(iframe_form.fields()[0].global_id(),
                                            final_callback.Get());
}

// Test the case where the bridge returns forms, but not the one we want.
TEST_F(AutofillDriverIOSTest, ExtractFormWithField_FormNotFound) {
  FieldGlobalId field_id{main_frame_driver()->GetFrameToken(),
                         test::MakeFieldRendererId()};
  FormData form_not_to_find = MakeForm(/*main_frame=*/true);

  // Setup the forms that the bridge should return upon calling
  // fetchFormsFiltered().
  std::vector<FormData> bridge_result = {form_not_to_find};
  [bridge() setForms:(bridge_result)];

  // Notify the driver of seeing this form so that the router can register it
  // along with its frame.
  main_frame_driver()->FormsSeen({form_not_to_find}, /*removed_forms=*/{});

  // Expect that `final_callback` will be called with a null form, since the
  // bridge couldn't find a form with the corresponding renderer id.
  base::MockCallback<
      base::OnceCallback<void(AutofillDriver*, const std::optional<FormData>&)>>
      final_callback;
  EXPECT_CALL(final_callback, Run(nullptr, Eq(std::nullopt)));
  main_frame_driver()->ExtractFormWithField(field_id, final_callback.Get());
}

// Tests that ScanForms works with scan throttling.
TEST_F(AutofillDriverIOSTest, ScanForms_Throttling) {
  // Use a custom completion handler to track calls.
  int fetch_calls = 0;
  auto callback =
      base::BindLambdaForTesting([&](FormFetchCompletion completion) {
        fetch_calls++;
        std::move(completion).Run({});
      });
  [bridge() setFetchFormsCompletionHandler:std::move(callback)];

  // Trigger a throttled scan.
  main_frame_driver()->ScanForms(/*immediately=*/false);

  // Verify that the fetch was NOT executed immediately.
  EXPECT_EQ(0, fetch_calls);

  // Trigger an immediate scan (forcing first scan behavior).
  main_frame_driver()->ScanForms(/*immediately=*/true);

  // Verify that the fetch WAS executed immediately.
  EXPECT_EQ(1, fetch_calls);
}

TEST_F(AutofillDriverIOSTest, Unregister_InvalidatesWeakPtrs) {
  auto weak_ptr = main_frame_driver()->GetWeakPtr();
  ASSERT_TRUE(weak_ptr);
  main_frame_driver()->Unregister();
  EXPECT_FALSE(weak_ptr);
}

// Tests that ScrollFieldIntoView on the main frame driver forwards the field
// renderer ID and main frame to the bridge.
TEST_F(AutofillDriverIOSTest, ScrollFieldIntoView_MainFrame) {
  FormData main_frame_form = MakeForm(/*main_frame=*/true);
  main_frame_driver()->FormsSeen({main_frame_form}, /*removed_forms=*/{});

  FieldRendererId field_id(123);
  FieldGlobalId global_id(main_frame_driver()->GetFrameToken(), field_id);

  main_frame_driver()->ScrollFieldIntoView(global_id);

  EXPECT_EQ(bridge().lastScrolledField, field_id);
  EXPECT_EQ(bridge().lastScrolledFrameId,
            main_frame_driver()->web_frame()->GetFrameId());
}

// Tests that ScrollFieldIntoView on a child frame is routed correctly.
TEST_F(AutofillDriverIOSTest, ScrollFieldIntoView_Iframe) {
  FormData iframe_form = MakeForm(/*main_frame=*/false);
  FormData main_frame_form = MakeForm(/*main_frame=*/true);
  main_frame_driver()->FormsSeen({main_frame_form}, /*removed_forms=*/{});
  iframe_driver()->FormsSeen({iframe_form}, /*removed_forms=*/{});

  FieldRendererId field_id(456);
  FieldGlobalId global_id(iframe_driver()->GetFrameToken(), field_id);

  main_frame_driver()->ScrollFieldIntoView(global_id);

  EXPECT_EQ(bridge().lastScrolledField, field_id);
  EXPECT_EQ(bridge().lastScrolledFrameId,
            iframe_driver()->web_frame()->GetFrameId());
}

// Test that `ScanForms` triggers form extraction on this driver frame and
// invokes `callback` passed upon success.
TEST_F(AutofillDriverIOSTest, ScanForms_WithCallback) {
  FormData main_frame_form = MakeForm(/*main_frame=*/true);
  [bridge() setForms:{main_frame_form}];

  base::test::TestFuture<bool> future;
  main_frame_driver()->ScanForms(/*immediately=*/true, future.GetCallback());

  EXPECT_TRUE(future.Get());
  EXPECT_EQ(bridge().formsSeenRunCount, 1);
}

// Test that `TriggerFormExtractionInAllFrames` triggers form extraction in all
// frames and notifies the bridge upon success.
TEST_F(AutofillDriverIOSTest, TriggerFormExtractionInAllFrames_Success) {
  FormData iframe_form = MakeForm(/*main_frame=*/false);
  FormData main_frame_form = MakeForm(/*main_frame=*/true);

  std::vector<FormData> bridge_result{iframe_form, main_frame_form};
  [bridge() setForms:bridge_result];

  base::test::TestFuture<bool> future;
  main_frame_driver()->TriggerFormExtractionInAllFrames(/*force=*/false,
                                                        future.GetCallback());

  EXPECT_TRUE(future.Get());
  // Forms seen should be notified for both frames since bridge returns forms.
  EXPECT_EQ(bridge().formsSeenRunCount, 2);
}

// Test that `TriggerFormExtractionInAllFrames` reports failure when fetching
// forms fails.
TEST_F(AutofillDriverIOSTest, TriggerFormExtractionInAllFrames_Failure) {
  auto callback =
      base::BindLambdaForTesting([](FormFetchCompletion completion) {
        std::move(completion).Run(std::nullopt);
      });
  [bridge() setFetchFormsCompletionHandler:std::move(callback)];

  base::test::TestFuture<bool> future;
  main_frame_driver()->TriggerFormExtractionInAllFrames(/*force=*/false,
                                                        future.GetCallback());

  EXPECT_FALSE(future.Get());
}

// Tests that `FetchFormsFilteredByName` runs its completion with `std::nullopt`
// when the driver's frame is gone, so that callers querying suggestion
// availability don't stall.
TEST_F(AutofillDriverIOSTest, FetchFormsFilteredByName_NoWebFrame) {
  std::unique_ptr<web::FakeWebFrame> unregistered_frame =
      web::FakeWebFrame::Create(kUnregisteredFrameId, /*is_main_frame=*/false,
                                GURL(kTestFrameOrigin));
  AutofillDriverIOS* driver =
      DriverForUnregisteredFrame(unregistered_frame.get());
  ASSERT_TRUE(driver);
  ASSERT_FALSE(driver->web_frame());

  base::test::TestFuture<std::optional<std::vector<FormData>>> future;
  driver->FetchFormsFilteredByName(kTestFormName, future.GetCallback());

  // Without a frame there is nothing to wait for: the completion must run
  // synchronously.
  ASSERT_TRUE(future.IsReady())
      << "The completion handler did not run synchronously.";
  EXPECT_EQ(future.Get(), std::nullopt);
}

// Tests that `ApplyFieldAction` routes to the target frame driver and invokes
// the bridge with the expected field, value, action type, and frame.
TEST_F(AutofillDriverIOSTest, ApplyFieldActionFillsFieldInFrame) {
  FormData iframe_form = MakeForm(/*main_frame=*/false);
  FormData main_frame_form = MakeForm(/*main_frame=*/true);
  main_frame_driver()->FormsSeen({main_frame_form}, /*removed_forms=*/{});
  iframe_driver()->FormsSeen({iframe_form}, /*removed_forms=*/{});
  ASSERT_FALSE(iframe_form.fields().empty());

  const FormFieldData& target_field = iframe_form.fields()[0];
  main_frame_driver()->ApplyFieldAction(mojom::FieldActionType::kReplaceAll,
                                        mojom::ActionPersistence::kFill,
                                        target_field.global_id(), u"filled");

  EXPECT_EQ(bridge().fillSpecificFormFieldRunCount, 1);
  EXPECT_EQ(bridge().lastFilledField, target_field.renderer_id());
  EXPECT_EQ(bridge().lastFilledValue, u"filled");
  EXPECT_EQ(bridge().lastFilledActionType, mojom::FieldActionType::kReplaceAll);
  ASSERT_TRUE(iframe_driver()->web_frame());
  EXPECT_EQ(bridge().lastFilledFrameId,
            iframe_driver()->web_frame()->GetFrameId());
}

// Tests that `ApplyFieldAction` skips invoking the bridge when the target
// driver's `web_frame()` is null.
TEST_F(AutofillDriverIOSTest, ApplyFieldActionSkipsBridgeWhenNoWebFrame) {
  std::unique_ptr<web::FakeWebFrame> unregistered_frame =
      web::FakeWebFrame::Create(kUnregisteredFrameId, /*is_main_frame=*/false,
                                GURL(kTestFrameOrigin));
  AutofillDriverIOS* driver =
      DriverForUnregisteredFrame(unregistered_frame.get());
  ASSERT_TRUE(driver);
  ASSERT_FALSE(driver->web_frame());

  // Register a form on `driver` so `AutofillDriverRouter::ApplyFieldAction`
  // resolves the field's frame token to `driver` and executes the callback.
  FormData form = MakeFormInFrame(*driver);
  ASSERT_FALSE(form.fields().empty());
  driver->FormsSeen({form}, /*removed_forms=*/{});

  main_frame_driver()->ApplyFieldAction(
      mojom::FieldActionType::kReplaceAll, mojom::ActionPersistence::kFill,
      form.fields()[0].global_id(), u"filled");

  EXPECT_EQ(bridge().fillSpecificFormFieldRunCount, 0);
}

// Tests that `AskForValuesToFill` forwards `trigger_source` through the router
// to the root driver's `AutofillManager::OnAskForValuesToFill`.
TEST_F(AutofillDriverIOSTest, AskForValuesToFill_ForwardsTriggerSource) {
  FormData iframe_form = MakeForm(/*main_frame=*/false);
  FormData main_frame_form = MakeForm(/*main_frame=*/true);

  main_frame_driver()->FormsSeen({main_frame_form}, /*removed_forms=*/{});
  iframe_driver()->FormsSeen({iframe_form}, /*removed_forms=*/{});
  ASSERT_EQ(iframe_driver()->GetParent(), main_frame_driver());

  MockAutofillManager* mock_manager = main_frame_manager();
  ASSERT_NE(nullptr, mock_manager);

  const FieldGlobalId field_id = iframe_form.fields()[0].global_id();
  EXPECT_CALL(
      *mock_manager,
      OnAskForValuesToFill(
          Property(&FormData::global_id, main_frame_form.global_id()), field_id,
          _, AutofillSuggestionTriggerSource::kTextFieldValueChanged, _, _));

  iframe_driver()->AskForValuesToFill(
      iframe_form, field_id,
      AutofillSuggestionTriggerSource::kTextFieldValueChanged);
}

// Tests that `IsMain` reflects the frame's main-frame status even
// when an iframe has no registered parent driver.
TEST_F(AutofillDriverIOSTest, IsMain) {
  EXPECT_TRUE(main_frame_driver()->IsMain());
  EXPECT_EQ(iframe_driver()->GetParent(), nullptr);
  EXPECT_FALSE(iframe_driver()->IsMain());
}

// Tests that `OnLanguageDetermined` only triggers form extraction from the
// main frame, not from an unparented iframe.
TEST_F(AutofillDriverIOSTest, OnLanguageDetermined_OnlyTriggersFromMainFrame) {
  // Disable scan throttling so `ScanForms(/*immediately=*/false)` invokes the
  // bridge synchronously.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillPageLanguageDetection},
      /*disabled_features=*/{kAutofillThrottleDocumentFormScanIos});

  ASSERT_EQ(iframe_driver()->GetParent(), nullptr);

  int fetch_calls = 0;
  [bridge() setFetchFormsCompletionHandler:base::BindLambdaForTesting(
                                               [&](FormFetchCompletion cb) {
                                                 ++fetch_calls;
                                                 std::move(cb).Run({});
                                               })];

  translate::LanguageDetectionDetails details;
  details.adopted_language = "en";

  iframe_driver()->GetAutofillManager().OnLanguageDetermined(details);
  EXPECT_EQ(fetch_calls, 0);

  // Triggers extraction across both fixture frames (main frame and iframe).
  main_frame_driver()->GetAutofillManager().OnLanguageDetermined(details);
  EXPECT_EQ(fetch_calls, 2);
}

// Test fixture with a form across frames where two frames are nested in the
// iframe, like on checkout pages that host card fields in iframes inside
// another iframe: main frame > iframe > {nested iframe 1, nested iframe 2}.
//
// Tests enable `kAutofillFixXhrForXframe` because it makes each frame keep the
// last interacted form of its own fields, which these tests check.
class AutofillDriverIOSNestedIframesTest : public AutofillDriverIOSTest {
 protected:
  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(AutofillDriverIOSTest::SetUp());

    nested_iframe_1_driver_ = CreateIframeDriver(kNestedIframe1Id);
    nested_iframe_2_driver_ = CreateIframeDriver(kNestedIframe2Id);
    main_frame_form_ = MakeFormInFrame(*main_frame_driver(), {iframe_driver()});
    iframe_form_ = MakeFormInFrame(
        *iframe_driver(),
        {nested_iframe_1_driver_.get(), nested_iframe_2_driver_.get()});
    nested_iframe_1_form_ = MakeFormInFrame(*nested_iframe_1_driver_);
    nested_iframe_2_form_ = MakeFormInFrame(*nested_iframe_2_driver_);

    // Notify the drivers of their forms from the top frame down, so that each
    // driver sets itself as the parent of the frames that its form hosts.
    main_frame_driver()->FormsSeen({main_frame_form_}, /*removed_forms=*/{});
    iframe_driver()->FormsSeen({iframe_form_}, /*removed_forms=*/{});
    nested_iframe_1_driver_->FormsSeen({nested_iframe_1_form_},
                                       /*removed_forms=*/{});
    nested_iframe_2_driver_->FormsSeen({nested_iframe_2_form_},
                                       /*removed_forms=*/{});
    ASSERT_EQ(iframe_driver()->GetParent(), main_frame_driver());
    ASSERT_EQ(nested_iframe_1_driver_->GetParent(), iframe_driver());
    ASSERT_EQ(nested_iframe_2_driver_->GetParent(), iframe_driver());
  }

  // Simulates the user typing in the field of `form`, which is in the frame of
  // `driver`.
  static void TypeInForm(AutofillDriverIOS& driver, const FormData& form) {
    driver.TextFieldValueChanged(form, form.fields()[0].global_id(),
                                 base::TimeTicks::Now());
  }

  // Simulates the page removing `form`, which is in the frame of `driver`.
  static void RemoveForm(AutofillDriverIOS& driver, const FormData& form) {
    driver.FormsRemoved(/*removed_forms=*/{form.renderer_id()},
                        /*removed_unowned_fields=*/{});
  }

  // Like `AutofillDriverIOSTest::RemoveAllFrames()`, but also resets the
  // drivers of the nested iframes first so that they don't dangle.
  void RemoveAllFrames() {
    nested_iframe_1_driver_ = nullptr;
    nested_iframe_2_driver_ = nullptr;
    AutofillDriverIOSTest::RemoveAllFrames();
  }

  // Nests a chain of `count` frames in the first nested iframe, and simulates
  // the user typing in the deepest one, which is `count + 1` levels below the
  // iframe.
  void TypeInFrameNestedInNestedIframe1(size_t count) {
    ASSERT_LE(count, kDeeperIframeIds.size());
    AutofillDriverIOS* parent = nested_iframe_1_driver_;
    for (size_t i = 0; i < count; ++i) {
      AutofillDriverIOS* child =
          CreateIframeDriver(std::string(kDeeperIframeIds[i]));
      parent->FormsSeen({MakeFormInFrame(*parent, {child})},
                        /*removed_forms=*/{});
      ASSERT_EQ(child->GetParent(), parent);
      parent = child;
    }
    FormData form = MakeFormInFrame(*parent);
    parent->FormsSeen({form}, /*removed_forms=*/{});
    TypeInForm(*parent, form);
  }

  // Matches the form across frames with the fields of all frames.
  auto IsFormAcrossFrames() const {
    auto has_field_of = [](const FormData& form) {
      return Property(&FormFieldData::global_id, form.fields()[0].global_id());
    };
    return Property(&FormData::fields,
                    UnorderedElementsAre(has_field_of(main_frame_form_),
                                         has_field_of(iframe_form_),
                                         has_field_of(nested_iframe_1_form_),
                                         has_field_of(nested_iframe_2_form_)));
  }

  FormData main_frame_form_;
  FormData iframe_form_;
  raw_ptr<AutofillDriverIOS> nested_iframe_1_driver_ = nullptr;
  raw_ptr<AutofillDriverIOS> nested_iframe_2_driver_ = nullptr;
  FormData nested_iframe_1_form_;
  FormData nested_iframe_2_form_;
};

// Tests that a submission clears the last interacted form of every frame in the
// submitted form, including frames nested in a child frame, so that none of
// these frames submits the form again.
TEST_F(AutofillDriverIOSNestedIframesTest,
       FormSubmitted_ClearsLastInteractedFormOfAllFramesInForm) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillClearLastInteractedFormInAllFramesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  base::HistogramTester histogram_tester;
  TypeInForm(*iframe_driver(), iframe_form_);
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);
  TypeInForm(*nested_iframe_2_driver_, nested_iframe_2_form_);

  // Removing the form of the first nested iframe submits the form.
  RemoveForm(*nested_iframe_1_driver_, nested_iframe_1_form_);
  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::XHR_SUCCEEDED, /*expected_count=*/1);

  // Removing the forms of the other frames doesn't submit the form again.
  RemoveForm(*nested_iframe_2_driver_, nested_iframe_2_form_);
  RemoveForm(*iframe_driver(), iframe_form_);
  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::XHR_SUCCEEDED, /*expected_count=*/1);
  histogram_tester.ExpectBucketCount(kFormSubmissionAfterFormRemovalHistogram,
                                     /*sample=*/false, /*expected_count=*/2);
}

// Tests that a submission keeps the last interacted form of a frame that has no
// field in the submitted form.
TEST_F(AutofillDriverIOSNestedIframesTest,
       FormSubmitted_KeepsLastInteractedFormOfFramesNotInForm) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillClearLastInteractedFormInAllFramesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  base::HistogramTester histogram_tester;

  // Add another iframe to another form of the main frame, so that the field of
  // the other iframe is in another form than the fields of the nested iframes.
  AutofillDriverIOS* other_iframe_driver = CreateIframeDriver(kOtherIframeId);
  FormData other_iframe_form = MakeFormInFrame(*other_iframe_driver);
  main_frame_driver()->FormsSeen(
      {MakeFormInFrame(*main_frame_driver(), {other_iframe_driver})},
      /*removed_forms=*/{});
  other_iframe_driver->FormsSeen({other_iframe_form}, /*removed_forms=*/{});
  ASSERT_EQ(other_iframe_driver->GetParent(), main_frame_driver());

  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);
  TypeInForm(*other_iframe_driver, other_iframe_form);

  // Removing the form of the first nested iframe submits the form of the nested
  // iframes. Removing the form of the other iframe then submits the other form.
  RemoveForm(*nested_iframe_1_driver_, nested_iframe_1_form_);
  RemoveForm(*other_iframe_driver, other_iframe_form);
  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::XHR_SUCCEEDED, /*expected_count=*/2);
}

// Tests the legacy behavior with
// `kAutofillClearLastInteractedFormInAllFramesIos` disabled: a submission
// clears the last interacted form of the child frames of the root form, but not
// of the frames nested in them, which submit the form again.
TEST_F(AutofillDriverIOSNestedIframesTest,
       FormSubmitted_KeepsLastInteractedFormOfNestedIframesIfFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillFixXhrForXframe},
      /*disabled_features=*/{kAutofillClearLastInteractedFormInAllFramesIos});
  base::HistogramTester histogram_tester;
  TypeInForm(*iframe_driver(), iframe_form_);
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);
  TypeInForm(*nested_iframe_2_driver_, nested_iframe_2_form_);

  RemoveForm(*nested_iframe_1_driver_, nested_iframe_1_form_);
  RemoveForm(*nested_iframe_2_driver_, nested_iframe_2_form_);
  RemoveForm(*iframe_driver(), iframe_form_);

  // Only the removal of the form of the second nested iframe submits the form
  // again.
  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::XHR_SUCCEEDED, /*expected_count=*/2);
  histogram_tester.ExpectBucketCount(kFormSubmissionAfterFormRemovalHistogram,
                                     /*sample=*/false, /*expected_count=*/1);
}

// Tests that the unload of an iframe with a last interacted form submits the
// form across frames, including the fields of the unloading iframe.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_SubmitsFormAcrossFrames) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionIframesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  ASSERT_TRUE(main_frame_manager());
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);

  EXPECT_CALL(*main_frame_manager(),
              OnFormSubmitted(IsFormAcrossFrames(),
                              mojom::SubmissionSource::FRAME_DETACHED, _));
  RemoveFrame(nested_iframe_1_driver_);
}

// Tests that the unload of an iframe without a last interacted form submits the
// last interacted form of a frame nested in it, like when a page removes an
// iframe that hosts card field iframes. The submission must contain the fields
// of the unloading iframe too. Also tests that the nested frames don't submit
// the form again when they unload too.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_SubmitsLastInteractedFormOfNestedIframe) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionIframesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  ASSERT_TRUE(main_frame_manager());
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);
  TypeInForm(*nested_iframe_2_driver_, nested_iframe_2_form_);

  EXPECT_CALL(*main_frame_manager(),
              OnFormSubmitted(IsFormAcrossFrames(),
                              mojom::SubmissionSource::FRAME_DETACHED, _));
  RemoveIframe();
  RemoveFrame(nested_iframe_1_driver_);
  RemoveFrame(nested_iframe_2_driver_);
}

// Tests that when the frames nested in an iframe unload before the iframe, the
// first of them submits the form and the others don't submit it again.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_NestedIframesUnloadingFirstSubmitOnce) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionIframesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  base::HistogramTester histogram_tester;
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);
  TypeInForm(*nested_iframe_2_driver_, nested_iframe_2_form_);

  RemoveFrame(nested_iframe_1_driver_);
  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::FRAME_DETACHED, /*expected_count=*/1);

  RemoveFrame(nested_iframe_2_driver_);
  RemoveIframe();
  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::FRAME_DETACHED, /*expected_count=*/1);
}

// Tests that the unload of an iframe submits the last interacted form of a
// frame four levels below it.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_SubmitsLastInteractedFormFourLevelsBelow) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionIframesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  base::HistogramTester histogram_tester;
  ASSERT_NO_FATAL_FAILURE(TypeInFrameNestedInNestedIframe1(/*count=*/3));

  RemoveIframe();

  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::FRAME_DETACHED, /*expected_count=*/1);
}

// Tests that the unload of an iframe ignores the last interacted form of a
// frame five levels below it.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_IgnoresLastInteractedFormFiveLevelsBelow) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionIframesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  base::HistogramTester histogram_tester;
  ASSERT_NO_FATAL_FAILURE(TypeInFrameNestedInNestedIframe1(/*count=*/4));

  RemoveIframe();

  histogram_tester.ExpectTotalCount(kAutofillSubmissionDetectionSourceHistogram,
                                    /*expected_count=*/0);
}

// Tests that the unload of an iframe submits nothing if neither the iframe nor
// the frames nested in it have a last interacted form, even if an ancestor
// frame has one.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_NoSubmissionWithoutLastInteractedForm) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionIframesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  base::HistogramTester histogram_tester;
  TypeInForm(*main_frame_driver(), main_frame_form_);

  RemoveIframe();

  histogram_tester.ExpectTotalCount(kAutofillSubmissionDetectionSourceHistogram,
                                    /*expected_count=*/0);
}

// Tests that the unload of the main frame submits nothing, even if the main
// frame and a frame nested in it have a last interacted form, because the main
// frame unloads only when the page opens a new document or the WebState is
// destroyed.
TEST_F(AutofillDriverIOSNestedIframesTest, MainFrameUnload_NoSubmission) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionIframesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  base::HistogramTester histogram_tester;
  TypeInForm(*main_frame_driver(), main_frame_form_);
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);

  RemoveMainFrame();

  histogram_tester.ExpectTotalCount(kAutofillSubmissionDetectionSourceHistogram,
                                    /*expected_count=*/0);
}

// Tests that the unload of an iframe doesn't submit its last interacted form
// after the web content process crashed, which unloads all frames.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_NoSubmissionIfWebStateCrashed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionIframesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  base::HistogramTester histogram_tester;
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);

  web_state().SetIsCrashed(true);
  RemoveFrame(nested_iframe_1_driver_);

  histogram_tester.ExpectTotalCount(kAutofillSubmissionDetectionSourceHistogram,
                                    /*expected_count=*/0);
}

// Tests that the unloads of iframes don't submit their last interacted forms
// during a cross-document navigation of the main frame, which unloads all
// frames in an arbitrary order, here the parent frames first.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_NoSubmissionDuringCrossDocumentNavigation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionIframesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  base::HistogramTester histogram_tester;
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);
  TypeInForm(*nested_iframe_2_driver_, nested_iframe_2_form_);

  web::FakeNavigationContext navigation;
  web_state().OnNavigationStarted(&navigation);
  RemoveMainFrame();
  RemoveIframe();
  RemoveFrame(nested_iframe_1_driver_);
  RemoveFrame(nested_iframe_2_driver_);

  histogram_tester.ExpectTotalCount(kAutofillSubmissionDetectionSourceHistogram,
                                    /*expected_count=*/0);
}

// Tests that the unload of an iframe submits its last interacted form once a
// cross-document navigation of the main frame has finished.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_SubmitsAfterCrossDocumentNavigationFinished) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionIframesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  base::HistogramTester histogram_tester;
  web::FakeNavigationContext navigation;
  navigation.SetHasCommitted(true);
  web_state().OnNavigationStarted(&navigation);
  web_state().OnNavigationFinished(&navigation);
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);

  RemoveFrame(nested_iframe_1_driver_);

  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::FRAME_DETACHED, /*expected_count=*/1);
}

// Tests that the unload of an iframe submits its last interacted form during a
// same-document navigation, which keeps the frames, like when a single-page
// checkout removes the card iframe and changes the URL.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_SubmitsDuringSameDocumentNavigation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionIframesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  base::HistogramTester histogram_tester;
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);

  web::FakeNavigationContext navigation;
  navigation.SetIsSameDocument(true);
  web_state().OnNavigationStarted(&navigation);
  RemoveFrame(nested_iframe_1_driver_);

  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::FRAME_DETACHED, /*expected_count=*/1);
}

// Tests that the unloads of iframes don't submit their last interacted forms
// when all frames are removed at once outside of a navigation, like when a
// navigation fails or web usage is disabled to clear browsing data.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_NoSubmissionWhenAllFramesAreRemoved) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionIframesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  base::HistogramTester histogram_tester;
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);
  TypeInForm(*nested_iframe_2_driver_, nested_iframe_2_form_);

  RemoveAllFrames();

  histogram_tester.ExpectTotalCount(kAutofillSubmissionDetectionSourceHistogram,
                                    /*expected_count=*/0);
}

// Tests that the unload of an iframe submits its last interacted form again
// after all frames were removed at once without a submission.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_SubmitsAfterAllFramesWereRemoved) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionIframesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  base::HistogramTester histogram_tester;
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);
  TypeInForm(*nested_iframe_2_driver_, nested_iframe_2_form_);
  RemoveAllFrames();

  AutofillDriverIOS* other_iframe_driver = CreateIframeDriver(kOtherIframeId);
  FormData other_iframe_form = MakeFormInFrame(*other_iframe_driver);
  other_iframe_driver->FormsSeen({other_iframe_form}, /*removed_forms=*/{});
  TypeInForm(*other_iframe_driver, other_iframe_form);
  RemoveFrameWithId(kOtherIframeId);

  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::FRAME_DETACHED, /*expected_count=*/1);
}

// Tests that the unload of an iframe doesn't submit its last interacted form
// with `kAutofillSubmissionDetectionIframesIos` disabled.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_NoSubmissionIfFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillFixXhrForXframe},
      /*disabled_features=*/{kAutofillSubmissionDetectionIframesIos});
  base::HistogramTester histogram_tester;
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);

  RemoveFrame(nested_iframe_1_driver_);

  histogram_tester.ExpectTotalCount(kAutofillSubmissionDetectionSourceHistogram,
                                    /*expected_count=*/0);
}

// Tests that the unload of the main frame doesn't activate the field trial of
// `kAutofillSubmissionDetectionIframesIos`, even if the main frame has a last
// interacted form.
TEST_F(AutofillDriverIOSNestedIframesTest,
       MainFrameUnload_DoesNotActivateTrial) {
  ScopedIframesSubmissionFieldTrial trial;
  TypeInForm(*main_frame_driver(), main_frame_form_);

  RemoveMainFrame();

  EXPECT_FALSE(trial.IsActive());
}

// Tests that the unload of an iframe doesn't activate the field trial if
// neither the iframe nor the frames nested in it have a last interacted form.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_DoesNotActivateTrialWithoutLastInteractedForm) {
  ScopedIframesSubmissionFieldTrial trial;
  TypeInForm(*main_frame_driver(), main_frame_form_);

  RemoveIframe();

  EXPECT_FALSE(trial.IsActive());
}

// Tests that the unload of an iframe with a last interacted form doesn't
// activate the field trial during a cross-document navigation of the main
// frame.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_DoesNotActivateTrialDuringCrossDocumentNavigation) {
  ScopedIframesSubmissionFieldTrial trial;
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);

  web::FakeNavigationContext navigation;
  web_state().OnNavigationStarted(&navigation);
  RemoveFrame(nested_iframe_1_driver_);

  EXPECT_FALSE(trial.IsActive());
}

// Tests that the unloads of iframes with last interacted forms don't activate
// the field trial when all frames are removed at once.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_DoesNotActivateTrialWhenAllFramesAreRemoved) {
  ScopedIframesSubmissionFieldTrial trial;
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);
  TypeInForm(*nested_iframe_2_driver_, nested_iframe_2_form_);

  RemoveAllFrames();

  EXPECT_FALSE(trial.IsActive());
}

// Tests that the unload of an iframe with a last interacted form activates the
// field trial and submits the form.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_ActivatesTrialWhenSubmitting) {
  ScopedIframesSubmissionFieldTrial trial;
  base::HistogramTester histogram_tester;
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);

  RemoveFrame(nested_iframe_1_driver_);

  EXPECT_TRUE(trial.IsActive());
  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::FRAME_DETACHED, /*expected_count=*/1);
}

// Tests that deleting the unloading frame's driver synchronously during the
// unload submission doesn't crash or use the erased driver entry afterwards.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_DriverDeletedDuringSubmission) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionIframesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  ASSERT_TRUE(main_frame_manager());
  base::HistogramTester histogram_tester;
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);
  const std::string frame_id =
      nested_iframe_1_driver_->web_frame()->GetFrameId();

  EXPECT_CALL(*main_frame_manager(),
              OnFormSubmitted(IsFormAcrossFrames(),
                              mojom::SubmissionSource::FRAME_DETACHED, _))
      .WillOnce([&] { driver_factory().DeleteDriver(frame_id); });
  RemoveFrame(nested_iframe_1_driver_);

  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::FRAME_DETACHED, /*expected_count=*/1);
}

// Tests that a re-entrant `WebFrameBecameUnavailable()` for the unloading frame
// during submission neither submits the form again nor crashes when the outer
// call resumes.
TEST_F(AutofillDriverIOSNestedIframesTest,
       IframeUnload_ReentrantWebFrameBecameUnavailable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionIframesIos,
                            kAutofillFixXhrForXframe},
      /*disabled_features=*/{});
  ASSERT_TRUE(main_frame_manager());
  base::HistogramTester histogram_tester;
  TypeInForm(*nested_iframe_1_driver_, nested_iframe_1_form_);
  const std::string frame_id =
      nested_iframe_1_driver_->web_frame()->GetFrameId();

  EXPECT_CALL(*main_frame_manager(),
              OnFormSubmitted(IsFormAcrossFrames(),
                              mojom::SubmissionSource::FRAME_DETACHED, _))
      .WillOnce([&] { NotifyWebFrameBecameUnavailable(frame_id); });
  RemoveFrame(nested_iframe_1_driver_);

  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::FRAME_DETACHED, /*expected_count=*/1);
}

}  // namespace

}  // namespace autofill
