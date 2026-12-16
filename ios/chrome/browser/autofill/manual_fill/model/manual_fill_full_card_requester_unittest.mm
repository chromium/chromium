// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_full_card_requester.h"

#import <memory>
#import <optional>
#import <string>
#import <utility>

#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "components/autofill/core/browser/data_model/payments/credit_card.h"
#import "components/autofill/core/browser/foundations/browser_autofill_manager_test_api.h"
#import "components/autofill/core/browser/payments/credit_card_access_manager.h"
#import "components/autofill/core/browser/payments/test_payments_autofill_client.h"
#import "components/autofill/core/browser/test_utils/autofill_test_util.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_driver_ios.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/autofill/ios/form_util/test_form_activity_tab_helper.h"
#import "ios/chrome/browser/autofill/manual_fill/model/full_card_request_result_delegate_bridge.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_injection_handler.h"
#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_constants.h"
#import "ios/chrome/browser/autofill/model/manual_fill_virtual_card_cache.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"
#import "url/origin.h"

// Fake delegate that records
// `onFullCardRequestSucceeded:fieldType:forWebState:` invocations.
@interface FakeFullCardRequestResultDelegate
    : NSObject <FullCardRequestResultDelegateObserving>

@property(nonatomic, assign) int callCount;
@property(nonatomic, assign) manual_fill::PaymentFieldType lastFieldType;
@property(nonatomic, assign) web::WebState* lastWebState;
@property(nonatomic, readonly) const autofill::CreditCard& lastCard;

@end

@implementation FakeFullCardRequestResultDelegate {
  autofill::CreditCard _lastCard;
}

- (void)onFullCardRequestSucceeded:(const autofill::CreditCard&)card
                         fieldType:(manual_fill::PaymentFieldType)fieldType
                       forWebState:(web::WebState*)webState {
  self.callCount++;
  _lastCard = card;
  self.lastFieldType = fieldType;
  self.lastWebState = webState;
}

- (const autofill::CreditCard&)lastCard {
  return _lastCard;
}

@end

namespace {

constexpr char kOriginAUrl[] = "https://localhost:8000/";
constexpr char kOriginBUrl[] = "https://localhost:8001/";
constexpr char kTestServerId[] = "test_server_id";
constexpr autofill::FormRendererId kFormId(1);
constexpr autofill::FieldRendererId kFieldAId(10);
constexpr autofill::FieldRendererId kFieldBId(20);

// `FakeWebState` subclass that allows simulating `IsBeingDestroyed()` returning
// true during teardown while `base::WeakPtr<web::WebState>` is still valid.
class DestroyingFakeWebState : public web::FakeWebState {
 public:
  bool IsBeingDestroyed() const override { return is_being_destroyed_; }

  void set_is_being_destroyed(bool is_being_destroyed) {
    is_being_destroyed_ = is_being_destroyed;
  }

 private:
  bool is_being_destroyed_ = false;
};

// `CreditCardAccessManager` subclass that captures the fetch callback so tests
// can simulate asynchronous focus, frame, or tab transitions before completion.
class CapturingCreditCardAccessManager
    : public autofill::CreditCardAccessManager {
 public:
  explicit CapturingCreditCardAccessManager(
      autofill::BrowserAutofillManager* manager)
      : autofill::CreditCardAccessManager(manager) {}

  void FetchCreditCard(
      const autofill::CreditCard* card,
      bool require_user_confirmation,
      OnCreditCardFetchedCallback on_credit_card_fetched) override {
    fetch_count_++;
    pending_callback_ = std::move(on_credit_card_fetched);
  }

  void CompleteFetch(const autofill::CreditCard& card) {
    ASSERT_TRUE(pending_callback_);
    std::move(pending_callback_).Run(card);
  }

  OnCreditCardFetchedCallback TakePendingCallback() {
    return std::move(pending_callback_);
  }

  int fetch_count() const { return fetch_count_; }

 private:
  int fetch_count_ = 0;
  OnCreditCardFetchedCallback pending_callback_;
};

class ManualFillFullCardRequesterTest : public PlatformTest {
 public:
  ManualFillFullCardRequesterTest()
      : web_state_list_(&web_state_list_delegate_) {}

  void SetUp() override {
    PlatformTest::SetUp();

    const GURL origin_a_url(kOriginAUrl);
    std::unique_ptr<DestroyingFakeWebState> web_state =
        CreateWebState(origin_a_url);
    web_state_ = web_state.get();

    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    frames_manager_ = frames_manager.get();
    auto main_frame = web::FakeWebFrame::CreateMainWebFrame(
        url::Origin::Create(origin_a_url));
    main_frame_ = main_frame.get();
    frames_manager_->AddWebFrame(std::move(main_frame));
    web_state_->SetWebFramesManager(
        autofill::AutofillJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld(),
        std::move(frames_manager));

    autofill_client_.emplace(web_state_, nil);
    autofill::BrowserAutofillManager& autofill_manager =
        autofill::AutofillDriverIOS::FromWebStateAndWebFrame(web_state_,
                                                             main_frame_)
            ->GetAutofillManager();
    auto capturing_access_manager =
        std::make_unique<CapturingCreditCardAccessManager>(&autofill_manager);
    credit_card_access_manager_ = capturing_access_manager.get();
    autofill::test_api(autofill_manager)
        .set_credit_card_access_manager(std::move(capturing_access_manager));

    web_state_list_.InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::AtIndex(0).Activate());

    test_form_activity_tab_helper_.emplace(web_state_);

    injection_handler_ = [[ManualFillInjectionHandler alloc]
          initWithWebStateList:&web_state_list_
          securityAlertHandler:nil
        reauthenticationModule:nil
          formSuggestionClient:nil
        autofillProviderGetter:base::NullCallback()];

    delegate_ = [[FakeFullCardRequestResultDelegate alloc] init];
    requester_ = [[ManualFillFullCardRequester alloc]
        initWithWebStateList:&web_state_list_
            injectionHandler:injection_handler_
              resultDelegate:delegate_];
  }

  void TearDown() override {
    [requester_ disconnect];
    requester_ = nil;
    delegate_ = nil;
    injection_handler_ = nil;
    test_form_activity_tab_helper_.reset();
    credit_card_access_manager_ = nullptr;
    // Destroy `autofill_client_` before `web_state_list_` destroys `web_state_`
    // so `AutofillDriverIOSFactory::WebStateDestroyed` runs on a live WebState.
    autofill_client_.reset();
    main_frame_ = nullptr;
    frames_manager_ = nullptr;
    web_state_ = nullptr;
    PlatformTest::TearDown();
  }

 protected:
  std::unique_ptr<DestroyingFakeWebState> CreateWebState(const GURL& url) {
    auto web_state = std::make_unique<DestroyingFakeWebState>();
    web_state->SetCurrentURL(url);
    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    navigation_manager->AddItem(url, ui::PAGE_TRANSITION_TYPED);
    navigation_manager->SetLastCommittedItem(
        navigation_manager->GetItemAtIndex(0));
    web_state->SetNavigationManager(std::move(navigation_manager));
    return web_state;
  }

  web::FakeWebFrame* AddChildFrame(
      const url::Origin& origin,
      const std::string& frame_id = web::kChildFakeFrameId) {
    auto child_frame =
        web::FakeWebFrame::Create(frame_id, /*is_main_frame=*/false, origin);
    web::FakeWebFrame* child_frame_ptr = child_frame.get();
    frames_manager_->AddWebFrame(std::move(child_frame));
    return child_frame_ptr;
  }

  void SimulateFocus(web::WebFrame* frame, autofill::FieldRendererId field_id) {
    autofill::FormActivityParams params;
    params.form_renderer_id = kFormId;
    params.field_renderer_id = field_id;
    params.field_type = autofill::FormActivityParams::FieldType::kText;
    params.type = autofill::FormActivityParams::ActivityType::kFocus;
    params.frame_id = frame->GetFrameId();
    params.has_user_gesture = true;
    test_form_activity_tab_helper_->FormActivityRegistered(frame, params);
  }

  void RequestCard(autofill::CreditCard::RecordType record_type,
                   manual_fill::PaymentFieldType field_type =
                       manual_fill::PaymentFieldType::kCardNumber) {
    autofill::CreditCard card = autofill::test::GetMaskedServerCard();
    card.set_server_id(kTestServerId);
    [requester_ requestFullCreditCard:card
               withBaseViewController:nil
                           recordType:record_type
                            fieldType:field_type];
  }

  void RequestVirtualCard(manual_fill::PaymentFieldType field_type =
                              manual_fill::PaymentFieldType::kCardNumber) {
    RequestCard(autofill::CreditCard::RecordType::kVirtualCard, field_type);
  }

  void StartVirtualCardFetch(web::WebFrame* frame,
                             manual_fill::PaymentFieldType field_type =
                                 manual_fill::PaymentFieldType::kCardNumber) {
    SimulateFocus(frame, kFieldAId);
    RequestVirtualCard(field_type);
    ASSERT_EQ(credit_card_access_manager_->fetch_count(), 1);
  }

  autofill::CreditCard CreateFetchedFullServerCard() {
    autofill::CreditCard fetched_card = autofill::test::GetFullServerCard();
    fetched_card.set_server_id(kTestServerId);
    fetched_card.set_cvc(u"123");
    return fetched_card;
  }

  void CompleteFetchAndExpectAborted() {
    EXPECT_FALSE(payments_client()->autofill_progress_dialog_closed());
    credit_card_access_manager_->CompleteFetch(CreateFetchedFullServerCard());
    EXPECT_EQ(delegate_.callCount, 0);
    EXPECT_EQ(ManualFillVirtualCardCache::FromWebState(web_state_), nullptr);
    EXPECT_TRUE(payments_client()->autofill_progress_dialog_closed());
  }

  autofill::payments::TestPaymentsAutofillClient* payments_client() {
    return static_cast<autofill::payments::TestPaymentsAutofillClient*>(
        autofill_client_->GetPaymentsAutofillClient());
  }

  web::WebTaskEnvironment task_environment_;
  FakeWebStateListDelegate web_state_list_delegate_;
  WebStateList web_state_list_;
  raw_ptr<DestroyingFakeWebState> web_state_ = nullptr;
  raw_ptr<web::FakeWebFramesManager> frames_manager_ = nullptr;
  raw_ptr<web::FakeWebFrame> main_frame_ = nullptr;
  std::optional<autofill::TestAutofillClientIOS> autofill_client_;
  raw_ptr<CapturingCreditCardAccessManager> credit_card_access_manager_ =
      nullptr;
  std::optional<autofill::TestFormActivityTabHelper>
      test_form_activity_tab_helper_;
  ManualFillInjectionHandler* injection_handler_ = nil;
  FakeFullCardRequestResultDelegate* delegate_ = nil;
  ManualFillFullCardRequester* requester_ = nil;
};

// Tests that card delivery and virtual card caching succeed when focus remains
// on the originating frame, origin, and field.
TEST_F(ManualFillFullCardRequesterTest,
       RequestFullCreditCardSucceedsWhenTargetContextUnchanged) {
  const url::Origin origin_a = url::Origin::Create(GURL(kOriginAUrl));
  StartVirtualCardFetch(main_frame_);

  const autofill::CreditCard fetched_card = CreateFetchedFullServerCard();
  credit_card_access_manager_->CompleteFetch(fetched_card);

  EXPECT_EQ(delegate_.callCount, 1);
  EXPECT_EQ(delegate_.lastFieldType,
            manual_fill::PaymentFieldType::kCardNumber);
  EXPECT_EQ(delegate_.lastWebState, web_state_.get());
  EXPECT_EQ(delegate_.lastCard.record_type(),
            autofill::CreditCard::RecordType::kVirtualCard);
  ManualFillVirtualCardCache* cache =
      ManualFillVirtualCardCache::FromWebState(web_state_);
  ASSERT_TRUE(cache);
  const autofill::CreditCard* cached_card =
      cache->GetUnmaskedCard(kTestServerId, origin_a);
  ASSERT_TRUE(cached_card);
  EXPECT_EQ(cached_card->record_type(),
            autofill::CreditCard::RecordType::kVirtualCard);
  EXPECT_EQ(cached_card->number(), fetched_card.number());
  EXPECT_EQ(cached_card->cvc(), fetched_card.cvc());
}

// Tests that card delivery still succeeds if the user focuses another field and
// returns to the original field before the fetch completes.
TEST_F(ManualFillFullCardRequesterTest,
       RequestFullCreditCardSucceedsWhenFocusReturnsToOriginalField) {
  StartVirtualCardFetch(main_frame_);

  SimulateFocus(main_frame_, kFieldBId);
  SimulateFocus(main_frame_, kFieldAId);

  credit_card_access_manager_->CompleteFetch(CreateFetchedFullServerCard());

  EXPECT_EQ(delegate_.callCount, 1);
}

// Tests that card delivery is aborted and the progress dialog is dismissed when
// focus shifts to a cross-origin iframe while fetching.
TEST_F(ManualFillFullCardRequesterTest,
       RequestFullCreditCardAbortsWhenFocusShiftsToDifferentOrigin) {
  const url::Origin origin_b = url::Origin::Create(GURL(kOriginBUrl));
  web::FakeWebFrame* child_frame = AddChildFrame(origin_b);

  StartVirtualCardFetch(main_frame_);
  SimulateFocus(child_frame, kFieldAId);

  CompleteFetchAndExpectAborted();
}

// Tests that card delivery is aborted and the progress dialog is dismissed when
// focus shifts to a different field in the same frame while fetching.
TEST_F(ManualFillFullCardRequesterTest,
       RequestFullCreditCardAbortsWhenFocusShiftsToDifferentField) {
  StartVirtualCardFetch(main_frame_, manual_fill::PaymentFieldType::kCVC);
  SimulateFocus(main_frame_, kFieldBId);

  CompleteFetchAndExpectAborted();
}

// Tests that card delivery is aborted and the progress dialog is dismissed when
// the focused frame is removed before the fetch completes.
TEST_F(ManualFillFullCardRequesterTest,
       RequestFullCreditCardAbortsWhenFocusedFrameRemoved) {
  const url::Origin origin_b = url::Origin::Create(GURL(kOriginBUrl));
  web::FakeWebFrame* child_frame = AddChildFrame(origin_b);
  const std::string child_frame_id = child_frame->GetFrameId();

  StartVirtualCardFetch(child_frame);
  frames_manager_->RemoveWebFrame(child_frame_id);

  CompleteFetchAndExpectAborted();
}

// Tests that card delivery is aborted and the progress dialog is dismissed when
// the active tab changes before the fetch completes.
TEST_F(ManualFillFullCardRequesterTest,
       RequestFullCreditCardAbortsWhenActiveTabChanges) {
  StartVirtualCardFetch(main_frame_);

  web_state_list_.InsertWebState(
      CreateWebState(GURL(kOriginBUrl)),
      WebStateList::InsertionParams::AtIndex(1).Activate());

  CompleteFetchAndExpectAborted();
}

// Tests that requests without a focused field, with opaque or non-HTTPS frame
// origins, or on an insecure top-level page are rejected before starting a card
// fetch.
TEST_F(ManualFillFullCardRequesterTest,
       RequestFullCreditCardRejectsInvalidInitialState) {
  const url::Origin http_origin =
      url::Origin::Create(GURL("http://insecure.example/"));

  // No field focused yet.
  RequestVirtualCard();
  EXPECT_EQ(credit_card_access_manager_->fetch_count(), 0);

  // Opaque-origin frame focused.
  web::FakeWebFrame* opaque_frame =
      AddChildFrame(url::Origin(), web::kChildFakeFrameId);
  SimulateFocus(opaque_frame, kFieldAId);
  RequestVirtualCard();
  EXPECT_EQ(credit_card_access_manager_->fetch_count(), 0);

  // Non-HTTPS frame focused.
  web::FakeWebFrame* http_frame =
      AddChildFrame(http_origin, web::kChildFakeFrameId2);
  SimulateFocus(http_frame, kFieldAId);
  RequestVirtualCard();
  EXPECT_EQ(credit_card_access_manager_->fetch_count(), 0);

  // HTTPS frame embedded in an insecure top-level page.
  auto* navigation_manager = static_cast<web::FakeNavigationManager*>(
      web_state_->GetNavigationManager());
  navigation_manager->AddItem(GURL("http://insecure.example/"),
                              ui::PAGE_TRANSITION_TYPED);
  navigation_manager->SetLastCommittedItem(
      navigation_manager->GetItemAtIndex(1));
  SimulateFocus(main_frame_, kFieldAId);
  RequestVirtualCard();
  EXPECT_EQ(credit_card_access_manager_->fetch_count(), 0);
}

// Tests that the progress dialog is still dismissed if the requester is
// deallocated while a card fetch is in flight.
TEST_F(ManualFillFullCardRequesterTest,
       RequestFullCreditCardClosesProgressDialogWhenRequesterDeallocated) {
  __weak ManualFillFullCardRequester* weak_requester = requester_;
  @autoreleasepool {
    StartVirtualCardFetch(main_frame_);
    requester_ = nil;
  }
  ASSERT_EQ(weak_requester, nil);

  CompleteFetchAndExpectAborted();
}

// Tests that card delivery, caching, and progress dialog dismissal are skipped
// if the WebState is being destroyed when the fetch completes.
TEST_F(ManualFillFullCardRequesterTest,
       RequestFullCreditCardIgnoresCompletionWhenWebStateBeingDestroyed) {
  StartVirtualCardFetch(main_frame_);
  web_state_->set_is_being_destroyed(true);

  credit_card_access_manager_->CompleteFetch(CreateFetchedFullServerCard());

  EXPECT_EQ(delegate_.callCount, 0);
  EXPECT_EQ(ManualFillVirtualCardCache::FromWebState(web_state_), nullptr);
  EXPECT_FALSE(payments_client()->autofill_progress_dialog_closed());
}

// Tests that card delivery is aborted and the progress dialog is dismissed if
// top-level page security degrades while a card fetch is in flight.
TEST_F(ManualFillFullCardRequesterTest,
       RequestFullCreditCardAbortsWhenTopLevelSecurityDegradesMidFetch) {
  StartVirtualCardFetch(main_frame_);

  auto* navigation_manager = static_cast<web::FakeNavigationManager*>(
      web_state_->GetNavigationManager());
  navigation_manager->AddItem(GURL("http://insecure.example/"),
                              ui::PAGE_TRANSITION_TYPED);
  navigation_manager->SetLastCommittedItem(
      navigation_manager->GetItemAtIndex(1));

  CompleteFetchAndExpectAborted();
}

// Tests that a regular masked server card fetch succeeds without populating the
// virtual card cache when the target context is unchanged.
TEST_F(ManualFillFullCardRequesterTest,
       RequestFullCreditCardMaskedServerCardSucceedsWithoutCaching) {
  SimulateFocus(main_frame_, kFieldAId);
  RequestCard(autofill::CreditCard::RecordType::kMaskedServerCard);
  ASSERT_EQ(credit_card_access_manager_->fetch_count(), 1);

  credit_card_access_manager_->CompleteFetch(CreateFetchedFullServerCard());

  EXPECT_EQ(delegate_.callCount, 1);
  EXPECT_EQ(delegate_.lastCard.record_type(),
            autofill::CreditCard::RecordType::kFullServerCard);
  EXPECT_EQ(ManualFillVirtualCardCache::FromWebState(web_state_), nullptr);
}

// Tests that a regular masked server card fetch aborts and closes the progress
// dialog when focus changes before completion.
TEST_F(ManualFillFullCardRequesterTest,
       RequestFullCreditCardMaskedServerCardAbortsWhenFocusChanges) {
  SimulateFocus(main_frame_, kFieldAId);
  RequestCard(autofill::CreditCard::RecordType::kMaskedServerCard);
  ASSERT_EQ(credit_card_access_manager_->fetch_count(), 1);
  SimulateFocus(main_frame_, kFieldBId);

  CompleteFetchAndExpectAborted();
}

// Tests that card delivery and caching are aborted and the progress dialog is
// dismissed when the delegate is deallocated while the requester stays alive.
TEST_F(ManualFillFullCardRequesterTest,
       RequestFullCreditCardAbortsWhenDelegateDeallocated) {
  __weak FakeFullCardRequestResultDelegate* weak_delegate = delegate_;
  @autoreleasepool {
    StartVirtualCardFetch(main_frame_);
    delegate_ = nil;
  }
  ASSERT_EQ(weak_delegate, nil);

  CompleteFetchAndExpectAborted();
}

// Tests that disconnecting the requester aborts any in-flight fetch without
// relying on deallocation timing.
TEST_F(ManualFillFullCardRequesterTest,
       RequestFullCreditCardAbortsWhenDisconnected) {
  StartVirtualCardFetch(main_frame_);
  [requester_ disconnect];

  CompleteFetchAndExpectAborted();
}

// Tests that fetch completion is safely ignored if the WebState is closed and
// destroyed before the fetch completes.
TEST_F(ManualFillFullCardRequesterTest,
       RequestFullCreditCardIgnoresCompletionWhenWebStateClosed) {
  StartVirtualCardFetch(main_frame_);
  autofill::CreditCardAccessManager::OnCreditCardFetchedCallback callback =
      credit_card_access_manager_->TakePendingCallback();
  ASSERT_TRUE(callback);

  test_form_activity_tab_helper_.reset();
  credit_card_access_manager_ = nullptr;
  autofill_client_.reset();
  main_frame_ = nullptr;
  frames_manager_ = nullptr;
  web_state_ = nullptr;
  web_state_list_.CloseWebStateAt(0, WebStateList::ClosingReason::kDefault);

  std::move(callback).Run(CreateFetchedFullServerCard());

  EXPECT_EQ(delegate_.callCount, 0);
}

}  // namespace
