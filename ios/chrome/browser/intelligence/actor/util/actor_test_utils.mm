// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/util/actor_test_utils.h"

#import <map>
#import <string>
#import <utility>

#import "base/functional/bind.h"
#import "base/location.h"
#import "base/run_loop.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "components/origin_gating/core/gateable_event.h"
#import "components/origin_gating/core/gating_decision.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_extractor_java_script_feature.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "net/base/apple/url_conversions.h"
#import "url/gurl.h"

namespace actor {

ActorFakeWebState::ActorFakeWebState() = default;

ActorFakeWebState::~ActorFakeWebState() = default;

void ActorFakeWebState::SetOnSetSustainedPageMode(base::OnceClosure callback) {
  on_set_sustained_page_mode_ = std::move(callback);
}

bool ActorFakeWebState::SetSustainedPageMode(web::SustainedPageMode mode) {
  const bool mode_changed = sustained_page_mode_ != mode;
  sustained_page_mode_ = mode;
  const bool should_reload = mode_changed && IsRealized() &&
                             IsWebUsageEnabled() && !HasOpener() &&
                             sustained_page_mode_change_reloads_;
  if (should_reload) {
    SetLoading(true);
  }

  if (on_set_sustained_page_mode_) {
    base::OnceClosure callback = std::move(on_set_sustained_page_mode_);
    std::move(callback).Run();
  }

  return should_reload;
}

CompletingFakeNavigationManager::CompletingFakeNavigationManager(
    web::FakeWebState* web_state)
    : web_state_(web_state) {}

CompletingFakeNavigationManager::~CompletingFakeNavigationManager() = default;

void CompletingFakeNavigationManager::LoadURLWithParams(
    const NavigationManager::WebLoadParams& params) {
  web::FakeNavigationManager::LoadURLWithParams(params);
  SimulateNavigation(params.url);
}

void CompletingFakeNavigationManager::GoBack() {
  web::FakeNavigationManager::GoBack();
  SimulateNavigation(GetLastCommittedItem() ? GetLastCommittedItem()->GetURL()
                                            : GURL());
}

void CompletingFakeNavigationManager::GoForward() {
  web::FakeNavigationManager::GoForward();
  SimulateNavigation(GetLastCommittedItem() ? GetLastCommittedItem()->GetURL()
                                            : GURL());
}

void CompletingFakeNavigationManager::SimulateNavigation(const GURL& url) {
  if (!auto_complete_) {
    return;
  }
  web::FakeNavigationContext context;
  context.SetUrl(url);
  context.SetHasCommitted(has_committed_);
  if (error_) {
    context.SetError(error_);
  }
  web_state_->OnNavigationStarted(&context);
  web_state_->OnNavigationFinished(&context);
}

ResponseSimulatingNavigationManager::ResponseSimulatingNavigationManager(
    web::FakeWebState* web_state)
    : web_state_(web_state) {}

ResponseSimulatingNavigationManager::~ResponseSimulatingNavigationManager() =
    default;

void ResponseSimulatingNavigationManager::LoadURLWithParams(
    const NavigationManager::WebLoadParams& params) {
  web::FakeNavigationManager::LoadURLWithParams(params);
  web_state_->SetLoading(true);
  auto context = std::make_unique<web::FakeNavigationContext>();
  context->SetUrl(params.url);
  web_state_->OnNavigationStarted(context.get());
  const GURL response_url = simulated_response_url_.value_or(params.url);
  context->SetUrl(response_url);
  NSString* mime_type =
      simulated_response_mime_type_.has_value()
          ? base::SysUTF8ToNSString(*simulated_response_mime_type_)
          : nil;
  NSURLResponse* response =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(response_url)
                                MIMEType:mime_type
                   expectedContentLength:0
                        textEncodingName:nil];
  const web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);
  web_state_->ShouldAllowResponse(
      response, response_info,
      base::BindOnce(&ResponseSimulatingNavigationManager::OnResponseDecision,
                     weak_ptr_factory_.GetWeakPtr(), std::move(context)));
}

void ResponseSimulatingNavigationManager::OnResponseDecision(
    std::unique_ptr<web::FakeNavigationContext> context,
    web::WebStatePolicyDecider::PolicyDecision decision) {
  last_response_decision_ = decision;
  web_state_->SetLoading(false);
  context->SetHasCommitted(decision.ShouldAllowNavigation());
  web_state_->OnNavigationFinished(context.get());
}

FakeOriginGatingCheckerDelegate::FakeOriginGatingCheckerDelegate(
    bool is_allowed)
    : is_allowed_(is_allowed) {}

FakeOriginGatingCheckerDelegate::~FakeOriginGatingCheckerDelegate() = default;

void FakeOriginGatingCheckerDelegate::DoesOriginRequireUserConfirmation(
    origin_gating::GatingDecisionContext* context,
    const origin_gating::GateableEvent& event,
    DoesOriginRequireUserConfirmationCallback callback) const {
  std::move(callback).Run(false);
}

void FakeOriginGatingCheckerDelegate::EvaluateEnterprisePolicy(
    const GURL& destination,
    EvaluateEnterprisePolicyCallback callback) const {
  std::move(callback).Run({.decision = origin_gating::Decision::kNoDecision});
}

void FakeOriginGatingCheckerDelegate::OnNoVerdict(
    origin_gating::GatingDecisionContext* context,
    const origin_gating::GateableEvent& event,
    bool requires_user_confirmation,
    base::OnceCallback<void(NoVerdictResult)> callback) {
  std::move(callback).Run({.is_allowed = is_allowed_,
                           .did_prompt_user = false,
                           .bypass_cache = true});
}

base::WeakPtr<FakeOriginGatingCheckerDelegate>
FakeOriginGatingCheckerDelegate::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

std::unique_ptr<ActorToolRequest> MakeSuccessfulActorToolRequest(
    web::WebStateID identifier) {
  return std::make_unique<ActorToolRequest>(
      MakeSuccessfulActorAction(identifier));
}

optimization_guide::proto::Action MakeSuccessfulActorAction(
    web::WebStateID identifier) {
  optimization_guide::proto::Action action;
  auto* wait = action.mutable_wait();
  wait->set_wait_time_ms(0);
  if (identifier.valid()) {
    wait->set_observe_tab_id(identifier.identifier());
  }
  return action;
}

std::unique_ptr<ActorToolRequest> MakeFailingActorToolRequest() {
  return std::make_unique<ActorToolRequest>(MakeFailingActorAction());
}

optimization_guide::proto::Action MakeFailingActorAction() {
  // This proto will fail initial validation when a tab_id is not set.
  optimization_guide::proto::Action action;
  action.mutable_click();
  return action;
}

optimization_guide::proto::AnnotatedPageContent BuildAnnotatedPageContent(
    std::string_view token,
    optimization_guide::proto::AnnotatedPageContentMode mode) {
  optimization_guide::proto::AnnotatedPageContent content;
  content.set_mode(mode);
  content.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token(std::string(token));
  return content;
}

std::unique_ptr<web::FakeWebState> CreateWebStateWithHangingExtraction(
    web::BrowserState* browser_state) {
  // URL of a page that a PageContext extraction accepts.
  static constexpr char kExtractableURL[] = "https://example.com";

  PageContextExtractorJavaScriptFeature* extractor_feature =
      PageContextExtractorJavaScriptFeature::GetInstance();
  web::test::OverrideJavaScriptFeatures(browser_state, {extractor_feature});

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetBrowserState(browser_state);
  web_state->SetCurrentURL(GURL(kExtractableURL));
  web_state->SetContentsMimeType("text/html");

  auto main_frame =
      web::FakeWebFrame::CreateMainWebFrame(GURL(kExtractableURL));
  main_frame->set_browser_state(browser_state);
  main_frame->set_force_timeout(true);
  auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
  frames_manager->AddWebFrame(std::move(main_frame));
  web_state->SetWebFramesManager(extractor_feature->GetSupportedContentWorld(),
                                 std::move(frames_manager));
  return web_state;
}

namespace {

// Returns true if `journal` contains an entry matching `event_name`,
// `entry_type` (if specified), and optional `detail_key`/`detail_value` filter.
bool HasMatchingJournalEntry(
    const AggregatedJournal& journal,
    std::string_view event_name,
    std::optional<mojom::JournalEntryType> entry_type,
    std::optional<std::string_view> detail_key = std::nullopt,
    std::optional<std::string_view> detail_value = std::nullopt) {
  for (auto it = journal.Items(); it; ++it) {
    const std::unique_ptr<AggregatedJournal::Entry>* entry_ptr = *it;
    if (!entry_ptr || !*entry_ptr || !(*entry_ptr)->data) {
      continue;
    }
    const AggregatedJournal::Entry* entry = entry_ptr->get();
    if (entry->data->event != event_name) {
      continue;
    }
    if (entry_type.has_value() && entry->data->type != *entry_type) {
      continue;
    }
    if (detail_key.has_value() && detail_value.has_value()) {
      bool found_detail = false;
      for (const auto& detail : entry->data->details) {
        if (detail && detail->key == *detail_key &&
            detail->value == *detail_value) {
          found_detail = true;
          break;
        }
      }
      if (!found_detail) {
        continue;
      }
    }
    return true;
  }
  return false;
}

}  // namespace

bool HasJournalEntry(const AggregatedJournal& journal,
                     std::string_view event_name,
                     std::optional<mojom::JournalEntryType> entry_type) {
  return HasMatchingJournalEntry(journal, event_name, entry_type);
}

bool HasJournalEntryWithDetail(
    const AggregatedJournal& journal,
    std::string_view event_name,
    std::string_view detail_key,
    std::string_view detail_value,
    std::optional<mojom::JournalEntryType> entry_type) {
  return HasMatchingJournalEntry(journal, event_name, entry_type, detail_key,
                                 detail_value);
}

RecordingJournalObserver::RecordingJournalObserver(AggregatedJournal& journal) {
  observation_.Observe(&journal);
}

RecordingJournalObserver::~RecordingJournalObserver() = default;

void RecordingJournalObserver::WillAddJournalEntry(
    const AggregatedJournal::Entry& entry) {
  entries_.push_back(entry.data.Clone());
}

std::vector<const mojom::JournalEntry*> RecordingJournalObserver::EntriesNamed(
    std::string_view event_name) const {
  std::vector<const mojom::JournalEntry*> matching_entries;
  for (const mojom::JournalEntryPtr& entry : entries_) {
    if (entry->event == event_name) {
      matching_entries.push_back(entry.get());
    }
  }
  return matching_entries;
}

std::optional<std::string> FindJournalDetail(const mojom::JournalEntry& entry,
                                             std::string_view key) {
  for (const mojom::JournalDetailsPtr& detail : entry.details) {
    if (detail && detail->key == key) {
      return detail->value;
    }
  }
  return std::nullopt;
}

testing::AssertionResult IsStrictlyNestedPerTrack(
    const std::vector<mojom::JournalEntryPtr>& entries) {
  // Each track keeps a stack of its open slices, and an end entry closes the
  // slice on top of its track's stack.
  std::map<uint64_t, std::vector<std::string_view>> open_slices_by_track;
  for (const mojom::JournalEntryPtr& entry : entries) {
    std::vector<std::string_view>& open_slices =
        open_slices_by_track[entry->track_uuid];
    switch (entry->type) {
      case mojom::JournalEntryType::kBegin:
        open_slices.push_back(entry->event);
        break;
      case mojom::JournalEntryType::kEnd:
        if (open_slices.empty()) {
          return testing::AssertionFailure()
                 << "`" << entry->event << "` ended on track "
                 << entry->track_uuid << " while no slice was open.";
        }
        if (open_slices.back() != entry->event) {
          return testing::AssertionFailure()
                 << "`" << entry->event << "` ended on track "
                 << entry->track_uuid << " while `" << open_slices.back()
                 << "` was the innermost open slice.";
        }
        open_slices.pop_back();
        break;
      case mojom::JournalEntryType::kInstant:
        break;
    }
  }
  for (const auto& [track_uuid, open_slices] : open_slices_by_track) {
    if (!open_slices.empty()) {
      return testing::AssertionFailure()
             << "`" << open_slices.back() << "` is still open on track "
             << track_uuid << " after the last entry.";
    }
  }
  return testing::AssertionSuccess();
}

void FlushCurrentSequence() {
  // Only drains the current thread, which is deterministic as the actor code
  // runs on a single sequence.
  base::RunLoop().RunUntilIdle();
}

void RunAlreadyPostedTasks() {
  // Quits once the tasks posted before it have run, so the tasks they post
  // stay pending.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

TestNavigationItem::TestNavigationItem(const GURL& url, bool has_post_data)
    : delegate_(web::NavigationItem::Create()), has_post_data_(has_post_data) {
  delegate_->SetURL(url);
}

TestNavigationItem::~TestNavigationItem() = default;

int TestNavigationItem::GetUniqueID() const {
  return delegate_->GetUniqueID();
}

void TestNavigationItem::SetOriginalRequestURL(const GURL& url) {
  delegate_->SetOriginalRequestURL(url);
}

const GURL& TestNavigationItem::GetOriginalRequestURL() const {
  return delegate_->GetOriginalRequestURL();
}

void TestNavigationItem::SetURL(const GURL& url) {
  delegate_->SetURL(url);
}

const GURL& TestNavigationItem::GetURL() const {
  return delegate_->GetURL();
}

void TestNavigationItem::SetReferrer(const web::Referrer& referrer) {
  delegate_->SetReferrer(referrer);
}

const web::Referrer& TestNavigationItem::GetReferrer() const {
  return delegate_->GetReferrer();
}

void TestNavigationItem::SetVirtualURL(const GURL& url) {
  delegate_->SetVirtualURL(url);
}

const GURL& TestNavigationItem::GetVirtualURL() const {
  return delegate_->GetVirtualURL();
}

void TestNavigationItem::SetTitle(const std::u16string& title) {
  delegate_->SetTitle(title);
}

const std::u16string& TestNavigationItem::GetTitle() const {
  return delegate_->GetTitle();
}

void TestNavigationItem::SetInternalScrollToTextFragment(
    const std::optional<std::string>& internal_scroll_to_text_fragment) {
  delegate_->SetInternalScrollToTextFragment(internal_scroll_to_text_fragment);
}

const std::optional<std::string>&
TestNavigationItem::GetInternalScrollToTextFragment() const {
  return delegate_->GetInternalScrollToTextFragment();
}

const std::u16string& TestNavigationItem::GetTitleForDisplay() const {
  return delegate_->GetTitleForDisplay();
}

void TestNavigationItem::SetTransitionType(ui::PageTransition transition_type) {
  delegate_->SetTransitionType(transition_type);
}

ui::PageTransition TestNavigationItem::GetTransitionType() const {
  return delegate_->GetTransitionType();
}

const web::FaviconStatus& TestNavigationItem::GetFaviconStatus() const {
  return delegate_->GetFaviconStatus();
}

void TestNavigationItem::SetFaviconStatus(
    const web::FaviconStatus& favicon_status) {
  delegate_->SetFaviconStatus(favicon_status);
}

const web::SSLStatus& TestNavigationItem::GetSSL() const {
  return delegate_->GetSSL();
}

web::SSLStatus& TestNavigationItem::GetSSL() {
  return delegate_->GetSSL();
}

void TestNavigationItem::SetTimestamp(base::Time timestamp) {
  delegate_->SetTimestamp(timestamp);
}

base::Time TestNavigationItem::GetTimestamp() const {
  return delegate_->GetTimestamp();
}

void TestNavigationItem::SetUserAgentType(web::UserAgentType type) {
  delegate_->SetUserAgentType(type);
}

web::UserAgentType TestNavigationItem::GetUserAgentType() const {
  return delegate_->GetUserAgentType();
}

void TestNavigationItem::SetSecurityScopedFileResource(NSData* data) {
  delegate_->SetSecurityScopedFileResource(data);
}

NSData* TestNavigationItem::GetSecurityScopedFileResource() {
  return delegate_->GetSecurityScopedFileResource();
}

bool TestNavigationItem::HasPostData() const {
  return has_post_data_;
}

web::NavigationItem::HttpRequestHeaders*
TestNavigationItem::GetHttpRequestHeaders() const {
  return delegate_->GetHttpRequestHeaders();
}

void TestNavigationItem::AddHttpRequestHeaders(
    HttpRequestHeaders* additional_headers) {
  delegate_->AddHttpRequestHeaders(additional_headers);
}

web::HttpsUpgradeType TestNavigationItem::GetHttpsUpgradeType() const {
  return delegate_->GetHttpsUpgradeType();
}

void TestNavigationItem::SetHttpsUpgradeType(
    web::HttpsUpgradeType https_upgrade_type) {
  delegate_->SetHttpsUpgradeType(https_upgrade_type);
}

}  // namespace actor
