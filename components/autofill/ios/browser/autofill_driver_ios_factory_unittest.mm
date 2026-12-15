// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/autofill/ios/browser/autofill_driver_ios_factory.h"

#import <memory>

#import "components/autofill/core/common/autofill_test_util.h"
#import "components/autofill/core/common/test_matchers.h"
#import "components/autofill/ios/browser/autofill_driver_ios.h"
#import "components/autofill/ios/browser/autofill_driver_ios_bridge.h"
#import "components/autofill/ios/browser/autofill_driver_ios_factory.h"
#import "components/autofill/ios/browser/autofill_driver_ios_factory_test_api.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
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
using ::testing::Property;
using ::testing::Ref;
using ::testing::Truly;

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

}  // namespace
}  // namespace autofill
