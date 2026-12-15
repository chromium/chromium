// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/autofill/ios/browser/autofill_driver_ios_factory.h"

#import <memory>
#import <optional>
#import <string>
#import <vector>

#import "base/containers/to_vector.h"
#import "base/feature_list.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/field_trial.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#import "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#import "components/autofill/core/common/autofill_test_util.h"
#import "components/autofill/core/common/form_data.h"
#import "components/autofill/core/common/form_field_data.h"
#import "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#import "components/autofill/core/common/test_matchers.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_driver_ios.h"
#import "components/autofill/ios/browser/autofill_driver_ios_bridge.h"
#import "components/autofill/ios/browser/autofill_driver_ios_factory.h"
#import "components/autofill/ios/browser/autofill_driver_ios_factory_test_api.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
#import "components/autofill/ios/browser/test_autofill_manager_injector.h"
#import "components/autofill/ios/common/features.h"
#import "components/autofill/ios/form_util/child_frame_registrar.h"
#import "ios/web/public/js_messaging/content_world.h"
#import "ios/web/public/navigation/navigation_type.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_test.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"

namespace autofill {
namespace {

using ::autofill::test::LazyRef;
using ::autofill::test::SaveArgPtr;
using ::testing::_;
using ::testing::AllOf;
using ::testing::Each;
using ::testing::Eq;
using ::testing::InSequence;
using ::testing::MockFunction;
using ::testing::NiceMock;
using ::testing::Property;
using ::testing::Ref;
using ::testing::ResultOf;
using ::testing::Truly;
using ::testing::UnorderedElementsAreArray;

using LifecycleState = AutofillDriver::LifecycleState;
using enum LifecycleState;

auto HasState(LifecycleState expected_state) {
  return Property("AutofillDriver::GetLifecycleState",
                  &AutofillDriver::GetLifecycleState, expected_state);
}

class MockWebFramesManagerObserver : public web::WebFramesManager::Observer {
 public:
  MockWebFramesManagerObserver() = default;
  MockWebFramesManagerObserver(const MockWebFramesManagerObserver&) = delete;
  MockWebFramesManagerObserver& operator=(const MockWebFramesManagerObserver&) =
      delete;
  ~MockWebFramesManagerObserver() override = default;
  MOCK_METHOD(void,
              WebFrameBecameAvailable,
              (web::WebFramesManager * web_frames_manager,
               web::WebFrame* web_frame),
              (override));
  MOCK_METHOD(void,
              WebFrameBecameUnavailable,
              (web::WebFramesManager * web_frames_manager,
               const std::string& frame_id,
               bool removing_all_frames),
              (override));
};

class MockAutofillDriverIOSFactoryObserver
    : public AutofillDriverIOSFactory::Observer {
 public:
  MockAutofillDriverIOSFactoryObserver() = default;
  MockAutofillDriverIOSFactoryObserver(
      const MockAutofillDriverIOSFactoryObserver&) = delete;
  MockAutofillDriverIOSFactoryObserver& operator=(
      const MockAutofillDriverIOSFactoryObserver&) = delete;
  ~MockAutofillDriverIOSFactoryObserver() override = default;
  MOCK_METHOD(void,
              OnAutofillDriverIOSFactoryDestroyed,
              (AutofillDriverIOSFactory & factory),
              (override));
  MOCK_METHOD(void,
              OnAutofillDriverIOSCreated,
              (AutofillDriverIOSFactory & factory, AutofillDriverIOS& driver),
              (override));
  MOCK_METHOD(void,
              OnAutofillDriverIOSStateChanged,
              (AutofillDriverIOSFactory & factory,
               AutofillDriverIOS& driver,
               AutofillDriver::LifecycleState old_state,
               AutofillDriver::LifecycleState new_state),
              (override));
};

class AutofillDriverIOSFactoryTest : public web::WebTest {
 public:
  AutofillDriverIOSFactoryTest() = default;
  ~AutofillDriverIOSFactoryTest() override = default;

  void SetUp() override {
    web::WebTest::SetUp();

    OverrideJavaScriptFeatures({AutofillJavaScriptFeature::GetInstance()});

    web_state_.SetWebFramesManager(
        content_world(), std::make_unique<web::FakeWebFramesManager>());
    web_state_.SetContentIsHTML(true);
    web_state_.SetBrowserState(GetBrowserState());
    web_frames_manager().AddObserver(&pre_factory_);
    client_ = std::make_unique<TestAutofillClientIOS>(&web_state_, nil);
    factory().AddObserver(&factory_observer_);
    web_frames_manager().AddObserver(&post_factory_);
  }

  void TearDown() override {
    web_frames_manager().RemoveObserver(&pre_factory_);
    factory().RemoveObserver(&factory_observer_);
    web_frames_manager().RemoveObserver(&post_factory_);
  }

  std::unique_ptr<web::FakeWebFrame> CreateFrame(
      bool is_main_frame,
      const std::string& frame_id = test::MakeLocalFrameToken().ToString()) {
    std::unique_ptr<web::FakeWebFrame> frame =
        web::FakeWebFrame::Create(frame_id, is_main_frame);
    frame->set_browser_state(GetBrowserState());
    return frame;
  }

  std::unique_ptr<web::FakeWebFrame> CreateMainFrame() {
    return CreateFrame(/*is_main_frame=*/true);
  }

  std::unique_ptr<web::FakeWebFrame> CreateChildFrame(
      const std::string& frame_id = test::MakeLocalFrameToken().ToString()) {
    return CreateFrame(/*is_main_frame=*/false, frame_id);
  }

  web::WebFrame* AddFrame(std::unique_ptr<web::WebFrame> frame) {
    web::WebFrame* raw = frame.get();
    web_frames_manager().AddWebFrame(std::move(frame));
    return raw;
  }

  void RemoveFrame(const std::string& frame_id) {
    web_frames_manager().RemoveWebFrame(frame_id);
  }

  AutofillDriverIOSFactory& factory() {
    return client_->GetAutofillDriverFactory();
  }

  TestAutofillClientIOS& client() { return *client_; }

  web::FakeWebState& web_state() { return web_state_; }

  MockWebFramesManagerObserver& pre_factory() { return pre_factory_; }

  MockWebFramesManagerObserver& post_factory() { return post_factory_; }

  MockAutofillDriverIOSFactoryObserver& factory_observer() {
    return factory_observer_;
  }

 private:
  web::ContentWorld content_world() {
    return AutofillJavaScriptFeature::GetInstance()->GetSupportedContentWorld();
  }

  web::FakeWebFramesManager& web_frames_manager() {
    return static_cast<web::FakeWebFramesManager&>(
        *web_state_.GetWebFramesManager(content_world()));
  }

  test::AutofillUnitTestEnvironment autofill_environment_;
  MockWebFramesManagerObserver pre_factory_;
  MockWebFramesManagerObserver post_factory_;
  MockAutofillDriverIOSFactoryObserver factory_observer_;
  std::unique_ptr<TestAutofillClientIOS> client_;
  web::FakeWebState web_state_;
};

enum class SourceOfRecursion {
  kOnAutofillDriverCreated,
  kOnAutofillDriverStateChanged
};

// The parameter specifies where the recursive events come from.
class AutofillDriverIOSFactoryTest_Recursion
    : public AutofillDriverIOSFactoryTest,
      public ::testing::WithParamInterface<SourceOfRecursion> {
 public:
  SourceOfRecursion source_of_recursion() const { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(
    AutofillDriverIOSFactoryTest,
    AutofillDriverIOSFactoryTest_Recursion,
    testing::Values(SourceOfRecursion::kOnAutofillDriverCreated,
                    SourceOfRecursion::kOnAutofillDriverStateChanged));

// Tests that DriverForFrame() tolerates recursive calls. These recursive calls
// come from AutofillDriverIOSFactory::Observer events.
TEST_P(AutofillDriverIOSFactoryTest_Recursion, RecursiveDriverForFrame) {
  // Creates 5 frames without associated drivers.
  std::unique_ptr<web::WebFrame> owned_frame = CreateMainFrame();
  std::set<std::unique_ptr<web::WebFrame>> frames;
  std::set<AutofillDriverIOS*> drivers;
  while (frames.size() < 100) {
    frames.insert(CreateChildFrame());
  }

  // Creates all the drivers in recursive DriverForFrame() calls.
  auto create_drivers = [&](AutofillDriverIOSFactory& factory,
                            AutofillDriverIOS& driver, auto...) {
    for (auto& frame : frames) {
      drivers.insert(test_api(factory).DriverForFrame(frame.get()));
    }
  };
  MockAutofillDriverIOSFactoryObserver observer;
  factory().AddObserver(&observer);
  EXPECT_CALL(observer, OnAutofillDriverIOSCreated)
      .WillRepeatedly(create_drivers);
  EXPECT_CALL(observer, OnAutofillDriverIOSStateChanged)
      .WillRepeatedly(create_drivers);
  switch (source_of_recursion()) {
    case SourceOfRecursion::kOnAutofillDriverCreated:
      EXPECT_CALL(observer, OnAutofillDriverIOSCreated)
          .WillRepeatedly(create_drivers);
      break;
    case SourceOfRecursion::kOnAutofillDriverStateChanged:
      EXPECT_CALL(observer, OnAutofillDriverIOSStateChanged)
          .WillRepeatedly(create_drivers);
      break;
  }

  // Triggers the recursion.
  EXPECT_EQ(test_api(factory()).num_drivers(), 0u);
  EXPECT_EQ(frames.size(), 100u);
  EXPECT_EQ(drivers.size(), 0u);
  test_api(factory()).DriverForFrame(frames.begin()->get());
  EXPECT_EQ(frames.size(), 100u);
  EXPECT_EQ(drivers.size(), 100u);
  EXPECT_EQ(test_api(factory()).num_drivers(), 100u);
  factory().RemoveObserver(&observer);

  // Validate that the drivers are still registered.
  EXPECT_EQ(test_api(factory()).num_drivers(), 100u);
  EXPECT_THAT(frames,
              Each(Truly([&](const std::unique_ptr<web::WebFrame>& frame) {
                return drivers.contains(
                    test_api(factory()).DriverForFrame(frame.get()));
              })));
}

// Two helper macros to make tests below more readable.
#define EXPECT_DRIVER_CREATED(driver_ptr_ptr)                                  \
  EXPECT_CALL(factory_observer(),                                              \
              OnAutofillDriverIOSCreated(Ref(factory()), HasState(kInactive))) \
      .WillOnce(SaveArgPtr<1>((driver_ptr_ptr)))
#define EXPECT_LIFECYCLE_CHANGE(driver_matcher, from, to)                  \
  EXPECT_CALL(factory_observer(),                                          \
              OnAutofillDriverIOSStateChanged(                             \
                  Ref(factory()), AllOf((driver_matcher), HasState((to))), \
                  (from), (to)))

// Tests that the basic lifecycle state changes of a driver.
TEST_F(AutofillDriverIOSFactoryTest, DriverLifecycle) {
  std::unique_ptr<web::WebFrame> owned_frame = CreateMainFrame();
  web::WebFrame* frame = owned_frame.get();
  AutofillDriverIOS* driver = nullptr;

  MockFunction<void(std::string_view)> checkpoint;
  {
    InSequence sequence;
    EXPECT_CALL(checkpoint, Call("Available"));
    EXPECT_CALL(checkpoint, Call("DriverForFrame"));
    EXPECT_DRIVER_CREATED(&driver);
    EXPECT_LIFECYCLE_CHANGE(LazyRef(driver), kInactive, kActive);
    EXPECT_CALL(checkpoint, Call("Unavailable"));
    EXPECT_LIFECYCLE_CHANGE(LazyRef(driver), kActive, kPendingDeletion);
    EXPECT_CALL(checkpoint, Call("Finish"));
  }

  checkpoint.Call("Available");
  AddFrame(std::move(owned_frame));
  checkpoint.Call("DriverForFrame");
  factory().DriverForFrame(frame);
  checkpoint.Call("Unavailable");
  RemoveFrame(frame->GetFrameId());
  checkpoint.Call("Finish");
}

// Tests that only the first call of DriverForFrame() triggers events.
TEST_F(AutofillDriverIOSFactoryTest, DriverForFrameCalledMultipleTimes) {
  std::unique_ptr<web::WebFrame> owned_frame = CreateMainFrame();
  web::WebFrame* frame = owned_frame.get();
  AutofillDriverIOS* driver = nullptr;

  MockFunction<void(std::string_view)> checkpoint;
  {
    InSequence sequence;
    EXPECT_CALL(checkpoint, Call("Available"));
    EXPECT_CALL(checkpoint, Call("DriverForFrame"));
    EXPECT_DRIVER_CREATED(&driver);
    EXPECT_LIFECYCLE_CHANGE(LazyRef(driver), kInactive, kActive);
    EXPECT_CALL(checkpoint, Call("Unavailable"));
    EXPECT_LIFECYCLE_CHANGE(LazyRef(driver), kActive, kPendingDeletion);
    EXPECT_CALL(checkpoint, Call("Finish"));
  }

  checkpoint.Call("Available");
  AddFrame(std::move(owned_frame));
  checkpoint.Call("DriverForFrame");
  factory().DriverForFrame(frame);
  factory().DriverForFrame(frame);
  factory().DriverForFrame(frame);
  checkpoint.Call("Unavailable");
  RemoveFrame(frame->GetFrameId());
  checkpoint.Call("Finish");
}

// Tests that the factory can manage multiple drivers.
TEST_F(AutofillDriverIOSFactoryTest, MultipleDrivers) {
  std::unique_ptr<web::WebFrame> owned_frame1 = CreateMainFrame();
  std::unique_ptr<web::WebFrame> owned_frame2 = CreateChildFrame();
  web::WebFrame* frame1 = owned_frame1.get();
  web::WebFrame* frame2 = owned_frame2.get();
  AutofillDriverIOS* driver1 = nullptr;
  AutofillDriverIOS* driver2 = nullptr;

  MockFunction<void(std::string_view)> checkpoint;
  {
    InSequence sequence;
    EXPECT_CALL(checkpoint, Call("Available"));
    EXPECT_CALL(checkpoint, Call("DriverForFrame"));
    EXPECT_DRIVER_CREATED(&driver1);
    EXPECT_LIFECYCLE_CHANGE(LazyRef(driver1), kInactive, kActive);
    EXPECT_DRIVER_CREATED(&driver2);
    EXPECT_LIFECYCLE_CHANGE(LazyRef(driver2), kInactive, kActive);
    EXPECT_CALL(checkpoint, Call("Unavailable"));
    EXPECT_LIFECYCLE_CHANGE(LazyRef(driver2), kActive, kPendingDeletion);
    EXPECT_LIFECYCLE_CHANGE(LazyRef(driver1), kActive, kPendingDeletion);
    EXPECT_CALL(checkpoint, Call("Finish"));
  }

  checkpoint.Call("Available");
  AddFrame(std::move(owned_frame1));
  AddFrame(std::move(owned_frame2));
  checkpoint.Call("DriverForFrame");
  factory().DriverForFrame(frame1);
  factory().DriverForFrame(frame2);
  checkpoint.Call("Unavailable");
  RemoveFrame(frame2->GetFrameId());
  RemoveFrame(frame1->GetFrameId());
  checkpoint.Call("Finish");
}

// Tests that the factory creates drivers lazily.
TEST_F(AutofillDriverIOSFactoryTest,
       DriverForFrameBetweenAvailableAndUnavailable) {
  std::unique_ptr<web::WebFrame> owned_frame = CreateMainFrame();
  web::WebFrame* frame = owned_frame.get();
  AutofillDriverIOS* driver = nullptr;

  MockFunction<void(std::string_view)> checkpoint;
  {
    InSequence sequence;
    EXPECT_CALL(checkpoint, Call("Available"));
    EXPECT_CALL(pre_factory(), WebFrameBecameAvailable);
    EXPECT_CALL(post_factory(), WebFrameBecameAvailable);
    EXPECT_CALL(checkpoint, Call("DriverForFrame"));
    EXPECT_DRIVER_CREATED(&driver);
    EXPECT_LIFECYCLE_CHANGE(LazyRef(driver), kInactive, kActive);
    EXPECT_CALL(checkpoint, Call("Unavailable"));
    EXPECT_CALL(pre_factory(), WebFrameBecameUnavailable);
    EXPECT_LIFECYCLE_CHANGE(LazyRef(driver), kActive, kPendingDeletion);
    EXPECT_CALL(post_factory(), WebFrameBecameUnavailable);
    EXPECT_CALL(checkpoint, Call("Finish"));
  }

  checkpoint.Call("Available");
  AddFrame(std::move(owned_frame));
  checkpoint.Call("DriverForFrame");
  factory().DriverForFrame(frame);
  checkpoint.Call("Unavailable");
  RemoveFrame(frame->GetFrameId());
  checkpoint.Call("Finish");
}

// Tests that DriverForFrame() creates a driver when called *before* the factory
// has been notified about WebFrameBecameAvailable().
TEST_F(AutofillDriverIOSFactoryTest, DriverForFrameBeforeAvailable) {
  std::unique_ptr<web::WebFrame> owned_frame = CreateMainFrame();
  web::WebFrame* frame = owned_frame.get();
  AutofillDriverIOS* driver = nullptr;

  MockFunction<void(std::string_view)> checkpoint;
  {
    InSequence sequence;
    EXPECT_CALL(checkpoint, Call("Available"));
    EXPECT_CALL(pre_factory(), WebFrameBecameAvailable).WillOnce([&] {
      factory().DriverForFrame(frame);
    });
    EXPECT_DRIVER_CREATED(&driver);
    EXPECT_LIFECYCLE_CHANGE(LazyRef(driver), kInactive, kActive);
    EXPECT_CALL(post_factory(), WebFrameBecameAvailable);
    EXPECT_CALL(checkpoint, Call("Unavailable"));
    EXPECT_CALL(pre_factory(), WebFrameBecameUnavailable);
    EXPECT_LIFECYCLE_CHANGE(LazyRef(driver), kActive, kPendingDeletion);
    EXPECT_CALL(post_factory(), WebFrameBecameUnavailable);
    EXPECT_CALL(checkpoint, Call("Finish"));
  }

  checkpoint.Call("Available");
  AddFrame(std::move(owned_frame));
  checkpoint.Call("Unavailable");
  RemoveFrame(frame->GetFrameId());
  checkpoint.Call("Finish");
}

// Tests that DriverForFrame() becomes nullptr *after* the factory has been
// notified about WebFrameBecameUnavailable().
TEST_F(AutofillDriverIOSFactoryTest, DriverForFrameAfterUnavailable) {
  std::unique_ptr<web::WebFrame> owned_frame = CreateMainFrame();
  web::WebFrame* frame = owned_frame.get();
  AutofillDriverIOS* driver = nullptr;

  MockFunction<void(std::string_view)> checkpoint;
  {
    InSequence sequence;
    EXPECT_CALL(checkpoint, Call("Available"));
    EXPECT_CALL(pre_factory(), WebFrameBecameAvailable);
    EXPECT_CALL(post_factory(), WebFrameBecameAvailable);
    EXPECT_CALL(checkpoint, Call("DriverForFrame"));
    EXPECT_DRIVER_CREATED(&driver);
    EXPECT_LIFECYCLE_CHANGE(LazyRef(driver), kInactive, kActive);
    EXPECT_CALL(checkpoint, Call("Unavailable"));
    EXPECT_CALL(pre_factory(), WebFrameBecameUnavailable).WillOnce([&] {
      EXPECT_EQ(factory().DriverForFrame(frame), driver);
    });
    EXPECT_LIFECYCLE_CHANGE(LazyRef(driver), kActive, kPendingDeletion);
    EXPECT_CALL(post_factory(), WebFrameBecameUnavailable).WillOnce([&] {
      EXPECT_EQ(factory().DriverForFrame(frame), nullptr);
    });
    EXPECT_CALL(checkpoint, Call("Finish"));
  }

  checkpoint.Call("Available");
  AddFrame(std::move(owned_frame));
  checkpoint.Call("DriverForFrame");
  factory().DriverForFrame(frame);
  checkpoint.Call("Unavailable");
  RemoveFrame(frame->GetFrameId());
  checkpoint.Call("Finish");
}

// Tests that DriverForFrame() returns nullptr when called *after* the factory
// has been notified about WebFrameBecameUnavailable() (i.e., when this is the
// only call).
TEST_F(AutofillDriverIOSFactoryTest, DriverForFrameAfterUnavailable2) {
  std::unique_ptr<web::WebFrame> owned_frame = CreateMainFrame();
  web::WebFrame* frame = owned_frame.get();

  MockFunction<void(std::string_view)> checkpoint;
  {
    InSequence sequence;
    EXPECT_CALL(checkpoint, Call("Available"));
    EXPECT_CALL(pre_factory(), WebFrameBecameAvailable);
    EXPECT_CALL(post_factory(), WebFrameBecameAvailable);
    EXPECT_CALL(checkpoint, Call("Unavailable"));
    EXPECT_CALL(pre_factory(), WebFrameBecameUnavailable);
    EXPECT_CALL(post_factory(), WebFrameBecameUnavailable).WillOnce([&] {
      EXPECT_EQ(factory().DriverForFrame(frame), nullptr);
    });
    EXPECT_CALL(checkpoint, Call("Finish"));
  }

  checkpoint.Call("Available");
  AddFrame(std::move(owned_frame));
  checkpoint.Call("Unavailable");
  RemoveFrame(frame->GetFrameId());
  checkpoint.Call("Finish");
}

// Tests that DriverForMainFrame() returns the driver for the main frame, and
// nullptr when no main frame exists.
TEST_F(AutofillDriverIOSFactoryTest, DriverForMainFrame) {
  EXPECT_EQ(factory().DriverForMainFrame(), nullptr);

  std::unique_ptr<web::WebFrame> child_frame = CreateChildFrame();
  AddFrame(std::move(child_frame));
  EXPECT_EQ(factory().DriverForMainFrame(), nullptr);

  std::unique_ptr<web::WebFrame> main_frame = CreateMainFrame();
  web::WebFrame* raw_main_frame = AddFrame(std::move(main_frame));
  EXPECT_EQ(factory().DriverForMainFrame(),
            factory().DriverForFrame(raw_main_frame));

  RemoveFrame(raw_main_frame->GetFrameId());
  EXPECT_EQ(factory().DriverForMainFrame(), nullptr);
}

// Tests that GetAutofillManagerForPrimaryMainFrame() returns the main frame's
// AutofillManager, and nullptr when no main frame exists.
TEST_F(AutofillDriverIOSFactoryTest, GetAutofillManagerForPrimaryMainFrame) {
  EXPECT_EQ(client().GetAutofillManagerForPrimaryMainFrame(), nullptr);

  std::unique_ptr<web::WebFrame> child_frame = CreateChildFrame();
  AddFrame(std::move(child_frame));
  EXPECT_EQ(client().GetAutofillManagerForPrimaryMainFrame(), nullptr);

  std::unique_ptr<web::WebFrame> main_frame = CreateMainFrame();
  web::WebFrame* raw_main_frame = AddFrame(std::move(main_frame));
  AutofillManager* manager = client().GetAutofillManagerForPrimaryMainFrame();
  ASSERT_TRUE(manager);
  EXPECT_EQ(manager,
            &factory().DriverForFrame(raw_main_frame)->GetAutofillManager());

  RemoveFrame(raw_main_frame->GetFrameId());
  EXPECT_EQ(client().GetAutofillManagerForPrimaryMainFrame(), nullptr);
}

// Tests that a cross-document navigation is in progress from its start until it
// finishes, regardless of whether it commits.
TEST_F(AutofillDriverIOSFactoryTest, CrossDocumentNavigationInProgress) {
  web::FakeNavigationContext aborted_navigation;
  web::FakeNavigationContext committed_navigation;
  committed_navigation.SetHasCommitted(true);
  EXPECT_FALSE(test_api(factory()).IsCrossDocumentNavigationInProgress());

  web_state().OnNavigationStarted(&aborted_navigation);
  EXPECT_TRUE(test_api(factory()).IsCrossDocumentNavigationInProgress());
  web_state().OnNavigationFinished(&aborted_navigation);
  EXPECT_FALSE(test_api(factory()).IsCrossDocumentNavigationInProgress());

  web_state().OnNavigationStarted(&committed_navigation);
  EXPECT_TRUE(test_api(factory()).IsCrossDocumentNavigationInProgress());
  web_state().OnNavigationFinished(&committed_navigation);
  EXPECT_FALSE(test_api(factory()).IsCrossDocumentNavigationInProgress());
}

// Tests that a same-document navigation is not a cross-document navigation in
// progress.
TEST_F(AutofillDriverIOSFactoryTest, SameDocumentNavigationNotInProgress) {
  web::FakeNavigationContext navigation;
  navigation.SetIsSameDocument(true);

  web_state().OnNavigationStarted(&navigation);
  EXPECT_FALSE(test_api(factory()).IsCrossDocumentNavigationInProgress());
}

// Tests that a same-document navigation doesn't create a driver for the main
// frame, since a new driver has no last interacted form to label.
TEST_F(AutofillDriverIOSFactoryTest, SameDocumentNavigationCreatesNoDriver) {
  AddFrame(CreateMainFrame());
  web::FakeNavigationContext navigation;
  navigation.SetIsSameDocument(true);

  web_state().OnNavigationStarted(&navigation);
  navigation.SetHasCommitted(true);
  web_state().OnNavigationFinished(&navigation);
  EXPECT_EQ(test_api(factory()).num_drivers(), 0u);
}

// Tests that a same-document navigation during a cross-document navigation does
// not end the cross-document navigation.
TEST_F(AutofillDriverIOSFactoryTest,
       SameDocumentNavigationDuringCrossDocumentNavigation) {
  web::FakeNavigationContext cross_document_navigation;
  web::FakeNavigationContext same_document_navigation;
  same_document_navigation.SetIsSameDocument(true);

  web_state().OnNavigationStarted(&cross_document_navigation);
  web_state().OnNavigationStarted(&same_document_navigation);
  web_state().OnNavigationFinished(&same_document_navigation);
  EXPECT_TRUE(test_api(factory()).IsCrossDocumentNavigationInProgress());

  web_state().OnNavigationFinished(&cross_document_navigation);
  EXPECT_FALSE(test_api(factory()).IsCrossDocumentNavigationInProgress());
}

// Tests that a cross-document navigation ends when it finishes, even if iOS
// reports its start again as a same-document navigation before it finishes.
TEST_F(AutofillDriverIOSFactoryTest, NavigationRestartedAsSameDocument) {
  web::FakeNavigationContext navigation;

  web_state().OnNavigationStarted(&navigation);
  navigation.SetIsSameDocument(true);
  web_state().OnNavigationStarted(&navigation);
  web_state().OnNavigationFinished(&navigation);
  EXPECT_FALSE(test_api(factory()).IsCrossDocumentNavigationInProgress());
}

// Tests that a replaced navigation that finishes after its replacement started
// does not end the replacement.
TEST_F(AutofillDriverIOSFactoryTest, ReplacedNavigationFinishesLate) {
  web::FakeNavigationContext replaced_navigation;
  web::FakeNavigationContext navigation;

  web_state().OnNavigationStarted(&replaced_navigation);
  web_state().OnNavigationStarted(&navigation);
  web_state().OnNavigationFinished(&replaced_navigation);
  EXPECT_TRUE(test_api(factory()).IsCrossDocumentNavigationInProgress());

  web_state().OnNavigationFinished(&navigation);
  EXPECT_FALSE(test_api(factory()).IsCrossDocumentNavigationInProgress());
}

// Tests that a replaced navigation that never finishes does not keep a
// cross-document navigation in progress.
TEST_F(AutofillDriverIOSFactoryTest, ReplacedNavigationNeverFinishes) {
  web::FakeNavigationContext replaced_navigation;
  web::FakeNavigationContext navigation;

  web_state().OnNavigationStarted(&replaced_navigation);
  web_state().OnNavigationStarted(&navigation);
  web_state().OnNavigationFinished(&navigation);
  EXPECT_FALSE(test_api(factory()).IsCrossDocumentNavigationInProgress());
}

// Tests that `DeleteDriver()` deletes the driver and blocks recreating it
// (including after remove and re-add) until a committed cross-document
// main-frame navigation.
TEST_F(AutofillDriverIOSFactoryTest, DeleteDriver) {
  web::WebFrame* frame = AddFrame(CreateChildFrame());
  const std::string frame_id = frame->GetFrameId();
  AutofillDriverIOS* driver = factory().DriverForFrame(frame);
  ASSERT_TRUE(driver);

  EXPECT_CALL(factory_observer(),
              OnAutofillDriverIOSStateChanged(Ref(factory()), Ref(*driver),
                                              kActive, kPendingDeletion));
  factory().DeleteDriver(frame_id);
  EXPECT_EQ(test_api(factory()).num_drivers(), 0u);
  EXPECT_EQ(factory().DriverForFrame(frame), nullptr);

  // Removing and re-adding the frame with the same ID stays blocked and does
  // not re-notify observers.
  RemoveFrame(frame_id);
  testing::Mock::VerifyAndClearExpectations(&factory_observer());
  web::WebFrame* readded = AddFrame(CreateChildFrame(frame_id));
  EXPECT_EQ(factory().DriverForFrame(readded), nullptr);

  // Only a committed cross-document navigation clears the block.
  auto finish_nav = [&](bool committed, bool same_doc) {
    web::FakeNavigationContext nav;
    nav.SetHasCommitted(committed);
    nav.SetIsSameDocument(same_doc);
    web_state().OnNavigationFinished(&nav);
  };
  finish_nav(/*committed=*/true, /*same_doc=*/true);
  EXPECT_EQ(factory().DriverForFrame(readded), nullptr);
  finish_nav(/*committed=*/false, /*same_doc=*/false);
  EXPECT_EQ(factory().DriverForFrame(readded), nullptr);
  finish_nav(/*committed=*/true, /*same_doc=*/false);
  EXPECT_NE(factory().DriverForFrame(readded), nullptr);

  // Deleting before a driver exists also blocks creation.
  web::WebFrame* unused_frame = AddFrame(CreateChildFrame());
  factory().DeleteDriver(unused_frame->GetFrameId());
  EXPECT_EQ(factory().DriverForFrame(unused_frame), nullptr);
}

// IDs of the frames in `AutofillDriverIOSFactoryNavigationSubmissionTest`.
// Iterating over the drivers by frame ID visits the iframes before the main
// frame, whose ID sorts last, and the child frame of the root iframe before the
// root iframe.
constexpr char kMainFrameId[] = "99999999999999999999999999999999";
constexpr char kIframeId[] = "11111111111111111111111111111111";
constexpr char kNestedIframeId[] = "22222222222222222222222222222222";
constexpr char kOtherIframeId[] = "33333333333333333333333333333333";
constexpr char kRemovedIframeId[] = "44444444444444444444444444444444";
constexpr char kIframeWithoutParentId[] = "55555555555555555555555555555555";
constexpr char kChildOfRootIframeId[] = "66666666666666666666666666666666";
constexpr char kRootIframeId[] = "77777777777777777777777777777777";

class MockAutofillManager : public BrowserAutofillManager {
 public:
  explicit MockAutofillManager(AutofillDriverIOS* driver)
      : BrowserAutofillManager(driver) {}
  MOCK_METHOD(void,
              OnFormSubmitted,
              (const FormData& form,
               mojom::SubmissionSource source,
               AutofillManager::RendererEventPassKey pass_key),
              (override));
};

// Test fixture for the submissions that the factory records when a script
// starts a navigation of the main frame to a new document, and for the source
// of the submissions after same-document navigations. The page has a form
// across frames: the form of the main frame hosts an iframe, whose form hosts a
// nested iframe.
class AutofillDriverIOSFactoryNavigationSubmissionTest
    : public AutofillDriverIOSFactoryTest {
 public:
  AutofillDriverIOSFactoryNavigationSubmissionTest() {
    // The tests rely on each frame keeping its own last interacted form and on
    // a submission clearing the last interacted forms of all frames of the
    // form, so they enable `kAutofillFixXhrForXframe` and
    // `kAutofillClearLastInteractedFormInAllFramesIos` even though they're
    // enabled by default.
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{kAutofillSubmissionDetectionNavigationIos,
                              kAutofillFixXhrForXframe,
                              kAutofillClearLastInteractedFormInAllFramesIos},
        /*disabled_features=*/{});
  }

  void SetUp() override {
    AutofillDriverIOSFactoryTest::SetUp();
    // `ChildFrameRegistrar` observes the frames of both content worlds.
    web_state().SetWebFramesManager(
        web::ContentWorld::kPageContentWorld,
        std::make_unique<web::FakeWebFramesManager>());
    // Replaces the manager of each new driver before other observers of the
    // factory observe it.
    autofill_manager_injector_ = std::make_unique<
        TestAutofillManagerInjectorIOS<NiceMock<MockAutofillManager>>>(
        &web_state());

    main_frame_driver_ = factory().DriverForFrame(
        AddFrame(CreateFrame(/*is_main_frame=*/true, kMainFrameId)));
    // The main frame hosts the root of the fixture's form across frames, so its
    // manager receives the submissions of that form.
    main_frame_manager_ = autofill_manager_injector_->GetForMainFrame();

    iframe_driver_ = CreateIframeDriver(kIframeId);
    nested_iframe_driver_ = CreateIframeDriver(kNestedIframeId);
    main_frame_form_ =
        MakeFormInFrame(*main_frame_driver_, iframe_driver_->GetFrameToken());
    iframe_form_ = MakeFormInFrame(*iframe_driver_,
                                   nested_iframe_driver_->GetFrameToken());
    nested_iframe_form_ = MakeFormInFrame(*nested_iframe_driver_);
    // Notifies the drivers of their forms from the top of the frame tree down,
    // so that each driver sets itself as the parent of the iframe that its form
    // hosts.
    main_frame_driver_->FormsSeen({main_frame_form_}, /*removed_forms=*/{});
    iframe_driver_->FormsSeen({iframe_form_}, /*removed_forms=*/{});
    nested_iframe_driver_->FormsSeen({nested_iframe_form_},
                                     /*removed_forms=*/{});
    ASSERT_EQ(iframe_driver_->GetParent(), main_frame_driver_);
    ASSERT_EQ(nested_iframe_driver_->GetParent(), iframe_driver_);
  }

 protected:
  // Returns the driver of a new iframe with ID `frame_id`, registered with
  // `RegisterIframe()`.
  AutofillDriverIOS* CreateIframeDriver(const std::string& frame_id) {
    AutofillDriverIOS* driver =
        factory().DriverForFrame(AddFrame(CreateChildFrame(frame_id)));
    RegisterIframe(driver->GetFrameToken());
    return driver;
  }

  // Registers the token with which the parent frame refers to the iframe
  // `frame`, so that the forms of the parent frame can host the iframe.
  void RegisterIframe(LocalFrameToken frame) {
    ChildFrameRegistrar::GetOrCreateForWebState(&web_state())
        ->RegisterMapping(GetRemoteFrameToken(frame), frame);
  }

  // Returns a form with one field in the frame of `driver`. The form hosts the
  // iframe `child_frame`, if any.
  static FormData MakeFormInFrame(
      const AutofillDriverIOS& driver,
      std::optional<LocalFrameToken> child_frame = std::nullopt) {
    FormData form = test::GetFormData(
        {.fields = {{}}, .host_frame = driver.GetFrameToken()});
    if (child_frame) {
      FrameTokenWithPredecessor hosted_frame;
      hosted_frame.token = GetRemoteFrameToken(*child_frame);
      form.set_child_frames({hosted_frame});
    }
    return form;
  }

  // Simulates that the user types in the field of `form`, which makes `form`
  // the last interacted form of `driver`.
  static void TypeInForm(AutofillDriverIOS& driver, const FormData& form) {
    driver.TextFieldValueChanged(form, form.fields()[0].global_id(),
                                 base::TimeTicks::Now());
  }

  // Simulates that the page removes `form`, which is in the frame of `driver`.
  static void RemoveForm(AutofillDriverIOS& driver, const FormData& form) {
    driver.FormsRemoved(/*removed_forms=*/{form.renderer_id()},
                        /*removed_unowned_fields=*/{});
  }

  // Returns a navigation of the main frame to a new document that a script on
  // the page started.
  static std::unique_ptr<web::FakeNavigationContext> CreateScriptNavigation() {
    auto navigation = std::make_unique<web::FakeNavigationContext>();
    navigation->SetIsRendererInitiated(true);
    navigation->SetNavigationType(web::NavigationType::kOther);
    return navigation;
  }

  // Simulates a navigation of the main frame within the same document, like
  // `history.pushState()`, which iOS reports as started and committed at once.
  void NavigateWithinDocument() {
    web::FakeNavigationContext navigation;
    navigation.SetIsSameDocument(true);
    navigation.SetIsRendererInitiated(true);
    web_state().OnNavigationStarted(&navigation);
    navigation.SetHasCommitted(true);
    web_state().OnNavigationFinished(&navigation);
  }

  // Matches a form whose fields are the fields of `renderer_forms`.
  static auto HasFieldsOf(const std::vector<FormData>& renderer_forms) {
    std::vector<FieldGlobalId> field_ids;
    for (const FormData& renderer_form : renderer_forms) {
      for (const FormFieldData& field : renderer_form.fields()) {
        field_ids.push_back(field.global_id());
      }
    }
    return ResultOf(
        "field IDs",
        [](const FormData& form) {
          return base::ToVector(form.fields(), &FormFieldData::global_id);
        },
        UnorderedElementsAreArray(field_ids));
  }

  // Matches the form across the main frame, the iframe and the nested iframe.
  auto IsFormAcrossFrames() const {
    return HasFieldsOf({main_frame_form_, iframe_form_, nested_iframe_form_});
  }

  raw_ptr<AutofillDriverIOS> main_frame_driver_ = nullptr;
  raw_ptr<MockAutofillManager> main_frame_manager_ = nullptr;
  raw_ptr<AutofillDriverIOS> iframe_driver_ = nullptr;
  raw_ptr<AutofillDriverIOS> nested_iframe_driver_ = nullptr;
  FormData main_frame_form_;
  FormData iframe_form_;
  FormData nested_iframe_form_;

 private:
  // Returns the token with which the parent frame of the iframe `frame` refers
  // to it.
  static RemoteFrameToken GetRemoteFrameToken(LocalFrameToken frame) {
    return RemoteFrameToken(frame.value());
  }

  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<TestAutofillManagerInjectorIOS<NiceMock<MockAutofillManager>>>
      autofill_manager_injector_;
};

// Tests that when a script starts a navigation to a new document, the last
// interacted form of the nested iframe is submitted as the form across frames,
// with the fields of all frames, and that the navigation doesn't submit it
// again when it commits.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       SubmitsFormAcrossFramesWhenScriptStartsNavigation) {
  TypeInForm(*nested_iframe_driver_, nested_iframe_form_);
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();

  EXPECT_CALL(
      *main_frame_manager_,
      OnFormSubmitted(IsFormAcrossFrames(),
                      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, _));
  web_state().OnNavigationStarted(navigation.get());
  testing::Mock::VerifyAndClearExpectations(main_frame_manager_.get());

  EXPECT_CALL(*main_frame_manager_, OnFormSubmitted).Times(0);
  navigation->SetHasCommitted(true);
  web_state().OnNavigationFinished(navigation.get());
}

// Tests that the last interacted form of the main frame is submitted with the
// fields of the iframes that it hosts.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       SubmitsLastInteractedFormOfMainFrame) {
  TypeInForm(*main_frame_driver_, main_frame_form_);
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();

  EXPECT_CALL(
      *main_frame_manager_,
      OnFormSubmitted(IsFormAcrossFrames(),
                      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, _));
  web_state().OnNavigationStarted(navigation.get());
}

// Tests that the form across frames is submitted once if both the main frame
// and the iframe have a last interacted form in it.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       SubmitsFormOnceIfMainFrameAndIframeHaveLastInteractedForms) {
  base::HistogramTester histogram_tester;
  TypeInForm(*main_frame_driver_, main_frame_form_);
  TypeInForm(*iframe_driver_, iframe_form_);
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();

  EXPECT_CALL(
      *main_frame_manager_,
      OnFormSubmitted(IsFormAcrossFrames(),
                      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, _));
  web_state().OnNavigationStarted(navigation.get());

  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, 1);
}

// Tests that the form across frames is submitted once if both the iframe and
// the nested iframe have a last interacted form in it, because the submission
// clears the last interacted forms of all frames of the form, not only of the
// child frames of its root.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       SubmitsFormOnceIfIframeAndNestedIframeHaveLastInteractedForms) {
  base::HistogramTester histogram_tester;
  TypeInForm(*iframe_driver_, iframe_form_);
  TypeInForm(*nested_iframe_driver_, nested_iframe_form_);
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();

  EXPECT_CALL(
      *main_frame_manager_,
      OnFormSubmitted(IsFormAcrossFrames(),
                      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, _));
  web_state().OnNavigationStarted(navigation.get());

  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, 1);
}

// Tests that the main frame submits its last interacted form before the iframe
// submits the form across frames, because that submission clears the last
// interacted form of the main frame, which is another form here.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       SubmitsOtherFormOfMainFrameBeforeFormAcrossFrames) {
  FormData other_form = MakeFormInFrame(*main_frame_driver_);
  main_frame_driver_->FormsSeen({other_form}, /*removed_forms=*/{});
  TypeInForm(*iframe_driver_, iframe_form_);
  TypeInForm(*main_frame_driver_, other_form);
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();

  InSequence sequence;
  EXPECT_CALL(
      *main_frame_manager_,
      OnFormSubmitted(HasFieldsOf({other_form}),
                      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, _));
  EXPECT_CALL(
      *main_frame_manager_,
      OnFormSubmitted(IsFormAcrossFrames(),
                      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, _));
  web_state().OnNavigationStarted(navigation.get());
}

// Tests that the main frame submits its last interacted form before an iframe
// whose driver doesn't know its parent, because the form of the iframe can
// still be in a form across frames whose root the main frame hosts.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       SubmitsOtherFormOfMainFrameBeforeIframeWithoutKnownParent) {
  // The main frame sees the form that hosts the iframe before the frame of the
  // iframe is available, so the driver of the iframe never learns its parent.
  const LocalFrameToken iframe_token(
      *DeserializeJavaScriptFrameId(kIframeWithoutParentId));
  RegisterIframe(iframe_token);
  FormData iframe_host_form =
      MakeFormInFrame(*main_frame_driver_, iframe_token);
  main_frame_driver_->FormsSeen({iframe_host_form}, /*removed_forms=*/{});
  AutofillDriverIOS* iframe_driver = factory().DriverForFrame(
      AddFrame(CreateChildFrame(kIframeWithoutParentId)));
  FormData iframe_form = MakeFormInFrame(*iframe_driver);
  iframe_driver->FormsSeen({iframe_form}, /*removed_forms=*/{});
  ASSERT_EQ(iframe_driver->GetParent(), nullptr);
  FormData other_form = MakeFormInFrame(*main_frame_driver_);
  main_frame_driver_->FormsSeen({other_form}, /*removed_forms=*/{});
  TypeInForm(*iframe_driver, iframe_form);
  TypeInForm(*main_frame_driver_, other_form);
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();

  InSequence sequence;
  EXPECT_CALL(
      *main_frame_manager_,
      OnFormSubmitted(HasFieldsOf({other_form}),
                      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, _));
  EXPECT_CALL(
      *main_frame_manager_,
      OnFormSubmitted(HasFieldsOf({iframe_host_form, iframe_form}),
                      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, _));
  web_state().OnNavigationStarted(navigation.get());
}

// Tests that an iframe without a known parent submits its last interacted form
// before its child frame, because the child frame's submission clears the last
// interacted form of the frame that hosts its root, which is another form here.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       SubmitsOtherFormOfIframeWithoutKnownParentBeforeItsChildFrame) {
  // No form of the main frame hosts the iframe, so its driver has no parent and
  // it hosts the roots of its own forms.
  AutofillDriverIOS* root_iframe_driver =
      factory().DriverForFrame(AddFrame(CreateChildFrame(kRootIframeId)));
  AutofillDriverIOS* child_driver = CreateIframeDriver(kChildOfRootIframeId);
  FormData root_form =
      MakeFormInFrame(*root_iframe_driver, child_driver->GetFrameToken());
  FormData other_form = MakeFormInFrame(*root_iframe_driver);
  FormData child_form = MakeFormInFrame(*child_driver);
  root_iframe_driver->FormsSeen({root_form, other_form}, /*removed_forms=*/{});
  child_driver->FormsSeen({child_form}, /*removed_forms=*/{});
  ASSERT_EQ(root_iframe_driver->GetParent(), nullptr);
  ASSERT_EQ(child_driver->GetParent(), root_iframe_driver);
  TypeInForm(*child_driver, child_form);
  TypeInForm(*root_iframe_driver, other_form);
  // The iframe hosts the roots of its forms, so its manager receives their
  // submissions.
  auto& root_iframe_manager = static_cast<MockAutofillManager&>(
      root_iframe_driver->GetAutofillManager());
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();

  InSequence sequence;
  EXPECT_CALL(
      root_iframe_manager,
      OnFormSubmitted(HasFieldsOf({other_form}),
                      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, _));
  EXPECT_CALL(
      root_iframe_manager,
      OnFormSubmitted(HasFieldsOf({root_form, child_form}),
                      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, _));
  web_state().OnNavigationStarted(navigation.get());
}

// Tests that iframes in different forms of the main frame each submit their
// form across frames.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       SubmitsFormsOfDifferentIframes) {
  base::HistogramTester histogram_tester;
  AutofillDriverIOS* other_iframe_driver = CreateIframeDriver(kOtherIframeId);
  FormData other_form = MakeFormInFrame(*main_frame_driver_,
                                        other_iframe_driver->GetFrameToken());
  FormData other_iframe_form = MakeFormInFrame(*other_iframe_driver);
  main_frame_driver_->FormsSeen({other_form}, /*removed_forms=*/{});
  other_iframe_driver->FormsSeen({other_iframe_form}, /*removed_forms=*/{});
  ASSERT_EQ(other_iframe_driver->GetParent(), main_frame_driver_);
  TypeInForm(*iframe_driver_, iframe_form_);
  TypeInForm(*other_iframe_driver, other_iframe_form);
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();

  EXPECT_CALL(
      *main_frame_manager_,
      OnFormSubmitted(IsFormAcrossFrames(),
                      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, _));
  EXPECT_CALL(
      *main_frame_manager_,
      OnFormSubmitted(HasFieldsOf({other_form, other_iframe_form}),
                      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, _));
  web_state().OnNavigationStarted(navigation.get());

  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, 2);
}

// Tests that the factory skips a driver that is deleted during an earlier
// submission, e.g. because the submission runs code that removes the frame of
// the driver.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       SkipsDriverDeletedDuringEarlierSubmission) {
  // Removing the iframe would otherwise submit its last interacted form.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kAutofillSubmissionDetectionIframesIos);
  base::HistogramTester histogram_tester;
  AutofillDriverIOS* removed_iframe_driver =
      CreateIframeDriver(kRemovedIframeId);
  FormData removed_iframe_host_form = MakeFormInFrame(
      *main_frame_driver_, removed_iframe_driver->GetFrameToken());
  FormData removed_iframe_form = MakeFormInFrame(*removed_iframe_driver);
  FormData other_form = MakeFormInFrame(*main_frame_driver_);
  main_frame_driver_->FormsSeen({removed_iframe_host_form},
                                /*removed_forms=*/{});
  removed_iframe_driver->FormsSeen({removed_iframe_form},
                                   /*removed_forms=*/{});
  main_frame_driver_->FormsSeen({other_form}, /*removed_forms=*/{});
  ASSERT_EQ(removed_iframe_driver->GetParent(), main_frame_driver_);
  TypeInForm(*removed_iframe_driver, removed_iframe_form);
  TypeInForm(*main_frame_driver_, other_form);
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();

  // The main frame goes first. Removing the iframe during its submission
  // deletes the driver of the iframe.
  EXPECT_CALL(
      *main_frame_manager_,
      OnFormSubmitted(HasFieldsOf({other_form}),
                      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, _))
      .WillOnce([&] { RemoveFrame(kRemovedIframeId); });
  web_state().OnNavigationStarted(navigation.get());

  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, 1);
}

// Tests that no form is submitted if
// `kAutofillSubmissionDetectionNavigationIos` is disabled.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoSubmissionIfFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kAutofillSubmissionDetectionNavigationIos);
  base::HistogramTester histogram_tester;
  TypeInForm(*nested_iframe_driver_, nested_iframe_form_);
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();

  EXPECT_CALL(*main_frame_manager_, OnFormSubmitted).Times(0);
  web_state().OnNavigationStarted(navigation.get());

  histogram_tester.ExpectTotalCount(kAutofillSubmissionDetectionSourceHistogram,
                                    0);
}

// Tests that no form is submitted for a navigation that the browser starts,
// even if it has the type of the navigations that scripts start.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoSubmissionForBrowserInitiatedNavigation) {
  base::HistogramTester histogram_tester;
  TypeInForm(*nested_iframe_driver_, nested_iframe_form_);
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();
  navigation->SetIsRendererInitiated(false);

  EXPECT_CALL(*main_frame_manager_, OnFormSubmitted).Times(0);
  web_state().OnNavigationStarted(navigation.get());

  histogram_tester.ExpectTotalCount(kAutofillSubmissionDetectionSourceHistogram,
                                    0);
}

// Tests that no form is submitted if the type of the navigation isn't known,
// e.g. for a navigation that the browser starts through `NavigationManager` and
// marks as renderer-initiated.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoSubmissionWithoutNavigationType) {
  base::HistogramTester histogram_tester;
  TypeInForm(*nested_iframe_driver_, nested_iframe_form_);
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();
  navigation->SetNavigationType(std::nullopt);

  EXPECT_CALL(*main_frame_manager_, OnFormSubmitted).Times(0);
  web_state().OnNavigationStarted(navigation.get());

  histogram_tester.ExpectTotalCount(kAutofillSubmissionDetectionSourceHistogram,
                                    0);
}

// Tests that no form is submitted for a navigation within the same document.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoSubmissionForSameDocumentNavigation) {
  base::HistogramTester histogram_tester;
  TypeInForm(*nested_iframe_driver_, nested_iframe_form_);
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();
  navigation->SetIsSameDocument(true);

  EXPECT_CALL(*main_frame_manager_, OnFormSubmitted).Times(0);
  web_state().OnNavigationStarted(navigation.get());

  histogram_tester.ExpectTotalCount(kAutofillSubmissionDetectionSourceHistogram,
                                    0);
}

// The parameter is the type of a navigation that the page started.
class AutofillDriverIOSFactoryNavigationSubmissionTest_IgnoredNavigationType
    : public AutofillDriverIOSFactoryNavigationSubmissionTest,
      public testing::WithParamInterface<web::NavigationType> {};

INSTANTIATE_TEST_SUITE_P(
    AutofillDriverIOSFactoryNavigationSubmissionTest,
    AutofillDriverIOSFactoryNavigationSubmissionTest_IgnoredNavigationType,
    testing::Values(web::NavigationType::kLinkActivated,
                    web::NavigationType::kFormSubmitted,
                    web::NavigationType::kBackForward,
                    web::NavigationType::kReload,
                    web::NavigationType::kFormResubmitted));

// Tests that no form is submitted for link clicks, form submissions,
// back/forward navigations, reloads and form resubmissions that the page
// starts.
TEST_P(AutofillDriverIOSFactoryNavigationSubmissionTest_IgnoredNavigationType,
       NoSubmission) {
  base::HistogramTester histogram_tester;
  TypeInForm(*nested_iframe_driver_, nested_iframe_form_);
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();
  navigation->SetNavigationType(GetParam());

  EXPECT_CALL(*main_frame_manager_, OnFormSubmitted).Times(0);
  web_state().OnNavigationStarted(navigation.get());

  histogram_tester.ExpectTotalCount(kAutofillSubmissionDetectionSourceHistogram,
                                    0);
}

// Tests that no form is submitted if no frame has a last interacted form.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoSubmissionWithoutLastInteractedForm) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();

  EXPECT_CALL(*main_frame_manager_, OnFormSubmitted).Times(0);
  web_state().OnNavigationStarted(navigation.get());

  histogram_tester.ExpectTotalCount(kAutofillSubmissionDetectionSourceHistogram,
                                    0);
}

// Scopes an inactive field trial that enables
// `kAutofillSubmissionDetectionNavigationIos`, so that tests can check when
// `base::FeatureList::IsEnabled()` activates it.
class ScopedNavigationSubmissionFieldTrial {
 public:
  static constexpr char kTrialName[] =
      "AutofillSubmissionDetectionNavigationIos";

  ScopedNavigationSubmissionFieldTrial() {
    // `Init()` backs up the global `FieldTrialList`, which
    // `InitWithFeatureList()` alone doesn't, so that the trial doesn't leak
    // into other tests.
    isolated_trial_scope_.Init();
    base::FieldTrial* trial =
        base::FieldTrialList::CreateFieldTrial(kTrialName, "Enabled");
    auto feature_list = std::make_unique<base::FeatureList>();
    feature_list->RegisterFieldTrialOverride(
        kAutofillSubmissionDetectionNavigationIos.name,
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

// Tests that a navigation that a script starts doesn't activate the field trial
// of `kAutofillSubmissionDetectionNavigationIos` if no frame has a last
// interacted form, so that navigations without a form to submit don't dilute
// the trial.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoFieldTrialActivationWithoutLastInteractedForm) {
  ScopedNavigationSubmissionFieldTrial field_trial;
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();

  web_state().OnNavigationStarted(navigation.get());

  EXPECT_FALSE(field_trial.IsActive());
}

// Tests that a navigation that a script starts activates the field trial of
// `kAutofillSubmissionDetectionNavigationIos` if a frame has a last interacted
// form.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       ActivatesFieldTrialWithLastInteractedForm) {
  ScopedNavigationSubmissionFieldTrial field_trial;
  TypeInForm(*nested_iframe_driver_, nested_iframe_form_);
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();
  ASSERT_FALSE(field_trial.IsActive());

  web_state().OnNavigationStarted(navigation.get());

  EXPECT_TRUE(field_trial.IsActive());
}

// Tests that a submission clears the last interacted form, so that the next
// navigation that a script starts doesn't submit the form again.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoSecondSubmissionOnNextNavigation) {
  base::HistogramTester histogram_tester;
  TypeInForm(*main_frame_driver_, main_frame_form_);
  std::unique_ptr<web::FakeNavigationContext> navigation =
      CreateScriptNavigation();
  std::unique_ptr<web::FakeNavigationContext> next_navigation =
      CreateScriptNavigation();

  web_state().OnNavigationStarted(navigation.get());
  web_state().OnNavigationStarted(next_navigation.get());

  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED, 1);
}

// Tests that the removal of the last interacted form of the main frame after a
// same-document navigation submits the form across frames with
// `SAME_DOCUMENT_NAVIGATION`, so that metrics can tell these submissions apart
// from other form removals.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       LabelsFormRemovalAfterSameDocumentNavigation) {
  base::HistogramTester histogram_tester;
  TypeInForm(*main_frame_driver_, main_frame_form_);
  NavigateWithinDocument();

  EXPECT_CALL(
      *main_frame_manager_,
      OnFormSubmitted(IsFormAcrossFrames(),
                      mojom::SubmissionSource::SAME_DOCUMENT_NAVIGATION, _));
  RemoveForm(*main_frame_driver_, main_frame_form_);

  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::SAME_DOCUMENT_NAVIGATION, 1);
}

// Tests that the removal of the last interacted form without a same-document
// navigation submits the form with `XHR_SUCCEEDED`.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoSameDocumentNavigationLabelWithoutNavigation) {
  TypeInForm(*main_frame_driver_, main_frame_form_);

  EXPECT_CALL(*main_frame_manager_,
              OnFormSubmitted(IsFormAcrossFrames(),
                              mojom::SubmissionSource::XHR_SUCCEEDED, _));
  RemoveForm(*main_frame_driver_, main_frame_form_);
}

// Tests that an edit after a same-document navigation removes the label, like
// on desktop, so that the label marks only the removals that follow a
// navigation without further edits.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoSameDocumentNavigationLabelIfUserEditsAfterNavigation) {
  TypeInForm(*main_frame_driver_, main_frame_form_);
  NavigateWithinDocument();
  TypeInForm(*main_frame_driver_, main_frame_form_);

  EXPECT_CALL(*main_frame_manager_,
              OnFormSubmitted(IsFormAcrossFrames(),
                              mojom::SubmissionSource::XHR_SUCCEEDED, _));
  RemoveForm(*main_frame_driver_, main_frame_form_);
}

// Tests that a same-document navigation before the user's first edit doesn't
// label the removal, e.g. when a single-page app opens its checkout with
// `history.pushState()` and the user then fills in the form.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoSameDocumentNavigationLabelIfNavigationPrecedesEdits) {
  NavigateWithinDocument();
  TypeInForm(*main_frame_driver_, main_frame_form_);

  EXPECT_CALL(*main_frame_manager_,
              OnFormSubmitted(IsFormAcrossFrames(),
                              mojom::SubmissionSource::XHR_SUCCEEDED, _));
  RemoveForm(*main_frame_driver_, main_frame_form_);
}

// Tests that the removal of the last interacted form of an iframe after a
// same-document navigation of the main frame keeps `XHR_SUCCEEDED`, because,
// like on desktop, only the navigating frame labels its submissions.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoSameDocumentNavigationLabelForIframeForm) {
  TypeInForm(*iframe_driver_, iframe_form_);
  NavigateWithinDocument();

  EXPECT_CALL(*main_frame_manager_,
              OnFormSubmitted(IsFormAcrossFrames(),
                              mojom::SubmissionSource::XHR_SUCCEEDED, _));
  RemoveForm(*iframe_driver_, iframe_form_);
}

// Tests that the removal of the last interacted form after a same-document
// navigation keeps `XHR_SUCCEEDED` if
// `kAutofillSubmissionDetectionNavigationIos` is disabled.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoSameDocumentNavigationLabelIfFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kAutofillSubmissionDetectionNavigationIos);
  TypeInForm(*main_frame_driver_, main_frame_form_);
  NavigateWithinDocument();

  EXPECT_CALL(*main_frame_manager_,
              OnFormSubmitted(IsFormAcrossFrames(),
                              mojom::SubmissionSource::XHR_SUCCEEDED, _));
  RemoveForm(*main_frame_driver_, main_frame_form_);
}

// Tests that the removal of the last interacted form without a same-document
// navigation doesn't activate the field trial of
// `kAutofillSubmissionDetectionNavigationIos`, because the feature doesn't
// change the source of that submission.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoFieldTrialActivationWithoutSameDocumentNavigation) {
  ScopedNavigationSubmissionFieldTrial field_trial;
  TypeInForm(*main_frame_driver_, main_frame_form_);

  RemoveForm(*main_frame_driver_, main_frame_form_);

  EXPECT_FALSE(field_trial.IsActive());
}

// Tests that a same-document navigation alone doesn't activate the field trial
// of `kAutofillSubmissionDetectionNavigationIos`, and that a later removal of
// the last interacted form does, because only that removal gets another
// submission source.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       ActivatesFieldTrialOnlyOnRemovalAfterSameDocumentNavigation) {
  ScopedNavigationSubmissionFieldTrial field_trial;
  TypeInForm(*main_frame_driver_, main_frame_form_);

  NavigateWithinDocument();
  EXPECT_FALSE(field_trial.IsActive());

  RemoveForm(*main_frame_driver_, main_frame_form_);
  EXPECT_TRUE(field_trial.IsActive());
}

// Tests that the removal of the last interacted formless field after a
// same-document navigation is labeled like the removal of a form.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       LabelsFormlessFieldRemovalAfterSameDocumentNavigation) {
  FormData formless_form =
      test::GetFormData({.fields = {{}},
                         .host_frame = main_frame_driver_->GetFrameToken(),
                         .renderer_id = FormRendererId()});
  main_frame_driver_->FormsSeen({formless_form}, /*removed_forms=*/{});
  TypeInForm(*main_frame_driver_, formless_form);
  NavigateWithinDocument();

  EXPECT_CALL(
      *main_frame_manager_,
      OnFormSubmitted(HasFieldsOf({formless_form}),
                      mojom::SubmissionSource::SAME_DOCUMENT_NAVIGATION, _));
  main_frame_driver_->FormsRemoved(
      /*removed_forms=*/{},
      /*removed_unowned_fields=*/{formless_form.fields()[0].renderer_id()});
}

// Tests that a same-document navigation that doesn't commit doesn't label the
// removal of the last interacted form.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoSameDocumentNavigationLabelIfNavigationDoesNotCommit) {
  TypeInForm(*main_frame_driver_, main_frame_form_);
  web::FakeNavigationContext navigation;
  navigation.SetIsSameDocument(true);
  web_state().OnNavigationStarted(&navigation);
  web_state().OnNavigationFinished(&navigation);

  EXPECT_CALL(*main_frame_manager_,
              OnFormSubmitted(IsFormAcrossFrames(),
                              mojom::SubmissionSource::XHR_SUCCEEDED, _));
  RemoveForm(*main_frame_driver_, main_frame_form_);
}

// Tests that a same-document navigation by itself doesn't submit the last
// interacted form, because single-page apps also navigate while the user is
// still filling in a form.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoSubmissionWhenSameDocumentNavigationFinishes) {
  base::HistogramTester histogram_tester;
  TypeInForm(*main_frame_driver_, main_frame_form_);

  EXPECT_CALL(*main_frame_manager_, OnFormSubmitted).Times(0);
  NavigateWithinDocument();

  histogram_tester.ExpectTotalCount(kAutofillSubmissionDetectionSourceHistogram,
                                    0);
}

// Tests that a removal that iOS processes before the same-document navigation
// keeps `XHR_SUCCEEDED`, and that the navigation doesn't submit the form again.
TEST_F(AutofillDriverIOSFactoryNavigationSubmissionTest,
       NoSameDocumentNavigationLabelForRemovalBeforeNavigation) {
  base::HistogramTester histogram_tester;
  TypeInForm(*main_frame_driver_, main_frame_form_);

  EXPECT_CALL(*main_frame_manager_,
              OnFormSubmitted(IsFormAcrossFrames(),
                              mojom::SubmissionSource::XHR_SUCCEEDED, _));
  RemoveForm(*main_frame_driver_, main_frame_form_);
  NavigateWithinDocument();

  histogram_tester.ExpectUniqueSample(
      kAutofillSubmissionDetectionSourceHistogram,
      mojom::SubmissionSource::XHR_SUCCEEDED, 1);
}

}  // namespace
}  // namespace autofill
