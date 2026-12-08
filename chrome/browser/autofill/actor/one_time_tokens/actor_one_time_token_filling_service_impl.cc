// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autofill/actor/one_time_tokens/actor_one_time_token_filling_service_impl.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/strings/string_split.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/affiliations/affiliation_service_factory.h"
#include "chrome/browser/autofill/actor/one_time_tokens/actor_one_time_token_filling_service_metrics.h"
#include "chrome/browser/autofill/gmail_otp_backend_factory.h"
#include "chrome/browser/autofill/gmail_otp_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "chrome/browser/ui/autofill/autofill_client_provider.h"
#include "chrome/browser/ui/autofill/autofill_client_provider_factory.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/affiliations/core/browser/affiliation_service.h"
#include "components/affiliations/core/browser/domain_matching/domain_relation_checker.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/content/browser/renderer_forms_from_browser_form.h"
#include "components/autofill/core/browser/actor/actor_filling_observer.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/autofill_trigger_source.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#include "components/autofill/core/browser/integrators/actor/actor_form_filling_types.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_suggestion.h"
#include "components/one_time_tokens/core/browser/gmail_otp_backend.h"
#include "components/one_time_tokens/core/browser/gmail_otp_flow.h"
#include "components/one_time_tokens/core/browser/gmail_otp_retriever.h"
#include "components/one_time_tokens/core/browser/gmail_otp_service.h"
#include "components/one_time_tokens/core/browser/one_time_token.h"
#include "components/one_time_tokens/core/browser/one_time_token_log_sink.h"
#include "components/one_time_tokens/core/common/one_time_token_features.h"
#include "components/one_time_tokens/core/common/one_time_token_switches.h"
#include "components/password_manager/core/browser/actor_login/actor_login_frame_util.h"
#include "components/security_interstitials/core/insecure_form_util.h"
#include "components/security_state/core/security_state.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"
#include "url/url_canon.h"
#include "url/url_constants.h"

namespace autofill {

using enum ActorOneTimeTokenFillingServiceRetrieveOtp;

using ::one_time_tokens::OneTimeTokenRetrievalError;

namespace {

// Retrieves the `AutofillManager` of `web_contents`'s primary main frame.
[[nodiscard]] base::expected<std::reference_wrapper<BrowserAutofillManager>,
                             ActorFormFillingError>
GetAutofillManager(content::WebContents& web_contents) {
  using enum ActorFormFillingError;

  Profile* const profile =
      Profile::FromBrowserContext(web_contents.GetBrowserContext());
  if (!profile) {
    return base::unexpected(kAutofillNotAvailable);
  }
  if (AutofillClientProviderFactory::GetForProfile(profile)
          .uses_platform_autofill()) {
    // This is currently only possible on Android platforms, but this check
    // guards against this becoming applicable for Desktop platforms as well.
    // It is a requirement for the cast to `BrowserAutofillManager` to be
    // safe.
    return base::unexpected(kAutofillNotAvailable);
  }

  ContentAutofillClient* const client =
      ContentAutofillClient::FromWebContents(&web_contents);
  if (!client) {
    return base::unexpected(kAutofillNotAvailable);
  }
  if (AutofillManager* autofill_manager =
          client->GetAutofillManagerForPrimaryMainFrame()) {
    return *static_cast<BrowserAutofillManager*>(autofill_manager);
  }
  return base::unexpected(kAutofillNotAvailable);
}

ActorOneTimeTokenFillingServiceRetrieveOtp MapError(
    OneTimeTokenRetrievalError error) {
  switch (error) {
    case OneTimeTokenRetrievalError::kUnknown:
      return kUnknownError;
    case OneTimeTokenRetrievalError::kSmsOtpBackendError:
    case OneTimeTokenRetrievalError::kSmsOtpBackendTimeout:
    case OneTimeTokenRetrievalError::kSmsOtpBackendPlatformNotSupported:
    case OneTimeTokenRetrievalError::kSmsOtpBackendApiNotAvailable:
    case OneTimeTokenRetrievalError::kSmsOtpBackendUserPermissionRequired:
    case OneTimeTokenRetrievalError::kSmsOtpGmscoreVersionNotSupported:
    case OneTimeTokenRetrievalError::kSmsOtpBackendInitializationFailed:
    case OneTimeTokenRetrievalError::kSmsOtpUnknown:
      NOTREACHED();
    case OneTimeTokenRetrievalError::kGmailOtpBackendAuthError:
      return kGmailOtpBackendAuthError;
    case OneTimeTokenRetrievalError::kGmailOtpBackendNetworkError:
      return kGmailOtpBackendNetworkError;
    case OneTimeTokenRetrievalError::kGmailOtpBackendInvalidResponse:
      return kGmailOtpBackendInvalidResponse;
    case OneTimeTokenRetrievalError::kGmailOtpUnknown:
      return kGmailOtpUnknown;
    case OneTimeTokenRetrievalError::kGmailOtpBackendApiNotAvailable:
      return kGmailOtpBackendApiNotAvailable;
    case OneTimeTokenRetrievalError::kGmailOtpBackendInitializationFailed:
      return kGmailOtpBackendInitializationFailed;
    case OneTimeTokenRetrievalError::
        kGmailOtpBackendSmartFeaturesInGmailConsentRequired:
      return kGmailOtpBackendSmartFeaturesInGmailConsentRequired;
    case OneTimeTokenRetrievalError::
        kGmailOtpBackendSmartFeaturesInOtherGoogleProductsConsentRequired:
      return kGmailOtpBackendSmartFeaturesInOtherGoogleProductsConsentRequired;
    case OneTimeTokenRetrievalError::
        kGmailOtpBackendDmaCrossProductSharingConsentRequired:
      return kGmailOtpBackendDmaCrossProductSharingConsentRequired;
    case OneTimeTokenRetrievalError::kGmailOtpBackendBadMessageReference:
      return kGmailOtpBackendBadMessageReference;
    case OneTimeTokenRetrievalError::kGmailOtpBackendMessageIdNotFound:
      return kGmailOtpBackendMessageIdNotFound;
    case OneTimeTokenRetrievalError::kGmailOtpBackendWrongTokenTypeRequested:
      return kGmailOtpBackendWrongTokenTypeRequested;
    case OneTimeTokenRetrievalError::kGmailOtpBackendOneTimeTokenExpired:
      return kGmailOtpBackendOneTimeTokenExpired;
    case OneTimeTokenRetrievalError::kGmailOtpBackendOtpAttributeNotFound:
      return kGmailOtpBackendOtpAttributeNotFound;
    case OneTimeTokenRetrievalError::kGmailOtpBackendServerError:
      return kGmailOtpBackendServerError;
    case OneTimeTokenRetrievalError::
        kGmailOtpBackendMessageAuthenticationFailed:
      return kGmailOtpBackendMessageAuthenticationFailed;
    case OneTimeTokenRetrievalError::kSubscriptionExpired:
      return kRetrievalTimeout;
    case OneTimeTokenRetrievalError::kGmailOtpSenderDomainMismatch:
      return kGmailOtpSenderDomainMismatch;
  }
}

// Checks whether a given form is considered mixed content. A form is mixed
// content if it is displayed on a secure context, but submits to an insecure
// one.
bool IsFormMixedContent(const AutofillClient& client,
                        const FormStructure& form) {
  return client.IsContextSecure() && form.target_url().is_valid() &&
         security_interstitials::IsInsecureFormAction(form.target_url());
}

bool HasCrossOriginAncestor(content::RenderFrameHost* rfh) {
  content::RenderFrameHost* parent = rfh->GetParentOrOuterDocument();
  const url::Origin& target_origin = rfh->GetLastCommittedOrigin();
  while (parent) {
    if (!parent->GetLastCommittedOrigin().IsSameOriginWith(target_origin)) {
      return true;
    }
    parent = parent->GetParentOrOuterDocument();
  }
  return false;
}

bool IsValidFrameAndOriginToFill(content::RenderFrameHost* rfh,
                                 const url::Origin& main_frame_origin) {
  if (!rfh) {
    return false;
  }
  // Note: `IsInPrimaryMainFrame()` returns true only for the primary main frame
  // document itself (it returns false if GetParent() is non-null). Therefore,
  // `rfh->GetParent()->IsInPrimaryMainFrame()` correctly identifies whether
  // `rfh` is a direct child of the primary main frame.
  bool is_direct_child =
      rfh->GetParent() && rfh->GetParent()->IsInPrimaryMainFrame();
  return actor_login::IsValidFrameAndOriginToFill(
      rfh->GetLastCommittedOrigin(), main_frame_origin,
      rfh->IsNestedWithinFencedFrame(), rfh->IsInPrimaryMainFrame(),
      is_direct_child, HasCrossOriginAncestor(rfh));
}

}  // namespace

ActorOneTimeTokenFillingServiceImpl::ActorOneTimeTokenFillingServiceImpl(
    Profile* profile,
    base::SafeRef<::actor::AggregatedJournal> journal,
    ::actor::TaskId task_id)
    : profile_(profile), journal_(journal), task_id_(task_id) {
  if (one_time_tokens::GmailOtpService* service =
          GmailOtpServiceFactory::GetForProfile(profile_);
      service && service->GetLogSink()) {
    log_subscription_ =
        service->GetLogSink()->AddLogHandler(base::BindRepeating(
            &ActorOneTimeTokenFillingServiceImpl::OnBackendLogMessage,
            base::Unretained(this)));
  }
}

ActorOneTimeTokenFillingServiceImpl::~ActorOneTimeTokenFillingServiceImpl() {
  // `ExecutionEngine` destroys this service before its `ToolController`, so a
  // pending operation here means the actor task ended mid-flight.
  if (retrieve_otp_callback_) {
    RecordActorOneTimeTokenFillingServiceRetrieveOtpOutcome(
        kCancelled, retrieve_otp_predicted_type_);
    if (retrieve_otp_start_time_) {
      RecordActorOneTimeTokenFillingServiceRetrieveOtpDuration(
          base::TimeTicks::Now() - *retrieve_otp_start_time_,
          ActorOtpRetrieveOtpDurationOutcome::kCancelled);
    }
  }
  // Any observer callback, pending or already posted, later runs with a null
  // service and records nothing, so there is no double count. A fill whose
  // result was posted but not yet delivered is also counted as cancelled.
  if (filling_observer_) {
    RecordActorOneTimeTokenFillingServiceFillOtp(
        ActorOneTimeTokenFillingServiceFillOtp::kCancelled);
  }
}

void ActorOneTimeTokenFillingServiceImpl::OnPasswordFillingStarted(
    content::WebContents* web_contents,
    const url::Origin& origin,
    const url::Origin& login_form_origin,
    bool should_use_strong_matching,
    base::span<const int> global_frame_ids) {
  if (!web_contents) {
    return;
  }
  content::FrameTreeNodeId sign_in_main_frame_id =
      web_contents->GetPrimaryMainFrame()->GetFrameTreeNodeId();
  std::vector<std::pair<content::FrameTreeNodeId, int>> initial_navigations =
      base::ToVector(global_frame_ids, [](int frame_id) {
        return std::pair(content::FrameTreeNodeId(frame_id), 0);
      });
  initial_navigations.emplace_back(sign_in_main_frame_id, 0);
  active_login_context_ = {origin, login_form_origin,
                           should_use_strong_matching,
                           base::flat_map<content::FrameTreeNodeId, int>(
                               std::move(initial_navigations))};
  Observe(web_contents);
}

void ActorOneTimeTokenFillingServiceImpl::DidFinishNavigation(
    content::NavigationHandle* handle) {
  if (!active_login_context_.has_value() || !handle->HasCommitted() ||
      handle->IsSameDocument()) {
    return;
  }
  content::FrameTreeNodeId navigating_id = handle->GetFrameTreeNodeId();
  auto it = active_login_context_->navigations_per_frame.find(navigating_id);
  if (it != active_login_context_->navigations_per_frame.end()) {
    it->second++;
  }
}

void ActorOneTimeTokenFillingServiceImpl::AbortLoginTracking() {
  active_login_context_ = std::nullopt;
  Observe(nullptr);
}

std::optional<ActorLoginContext>
ActorOneTimeTokenFillingServiceImpl::ConsumeLoginContext() {
  Observe(nullptr);
  return std::exchange(active_login_context_, std::nullopt);
}

std::optional<url::Origin>
ActorOneTimeTokenFillingServiceImpl::GetLoginContextOrigin() const {
  if (!active_login_context_) {
    return std::nullopt;
  }
  return active_login_context_->origin;
}

std::optional<url::Origin>
ActorOneTimeTokenFillingServiceImpl::GetLoginContextFormOrigin() const {
  if (!active_login_context_) {
    return std::nullopt;
  }
  return active_login_context_->login_form_origin;
}

bool ActorOneTimeTokenFillingServiceImpl::
    GetLoginContextShouldUseStrongMatching() const {
  return active_login_context_.has_value() &&
         active_login_context_->should_use_strong_matching;
}

void ActorOneTimeTokenFillingServiceImpl::RetrieveOtp(
    content::WebContents* web_contents,
    const url::Origin& otp_frame_origin,
    const std::vector<FieldGlobalId>& trigger_field_ids,
    bool allow_psl_matching,
    PredictedOtpType predicted_otp_type,
    RetrieveOtpCallback callback) {
  if (!web_contents) {
    RecordActorOneTimeTokenFillingServiceRetrieveOtpOutcome(kNullTab,
                                                            predicted_otp_type);
    journal_->Log(
        GURL(), task_id_, "ActorOneTimeTokenFillingServiceImpl::RetrieveOtp",
        ::actor::JournalDetailsBuilder().AddError("Null WebContents.").Build());
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            std::move(callback),
            base::unexpected(OneTimeTokenRetrievalError::kGmailOtpUnknown)));
    return;
  }

  const GURL url = web_contents->GetLastCommittedURL();

  journal_->Log(url, task_id_,
                "ActorOneTimeTokenFillingServiceImpl::RetrieveOtp",
                ::actor::JournalDetailsBuilder()
                    .Add("otp_frame_origin", otp_frame_origin.Serialize())
                    .Add("allow_psl_matching", allow_psl_matching)
                    .Build());

  std::string mock_otp =
      base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
          one_time_tokens::switches::kMockOtpValue);
  if (!mock_otp.empty()) {
    RecordActorOneTimeTokenFillingServiceRetrieveOtpOutcome(kMockOtp,
                                                            predicted_otp_type);
    journal_->Log(url, task_id_,
                  "ActorOneTimeTokenFillingServiceImpl::RetrieveOtp",
                  ::actor::JournalDetailsBuilder()
                      .Add("status", "Using mock OTP")
                      .Build());
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback),
                                  RetrievedOtp{.value = std::move(mock_otp)}));
    return;
  }

  // TODO(b/502907994): Do we want to check for incognito profiles here?
  // Gemini should not be available in incognito, but should we check just to
  // be sure (and future-proof)?
  one_time_tokens::GmailOtpService* const service =
      GmailOtpServiceFactory::GetForProfile(profile_);
  if (!service || !service->GetBackend()) {
    RecordActorOneTimeTokenFillingServiceRetrieveOtpOutcome(kNoService,
                                                            predicted_otp_type);
    journal_->Log(url, task_id_,
                  "ActorOneTimeTokenFillingServiceImpl::RetrieveOtp",
                  ::actor::JournalDetailsBuilder()
                      .AddError("GmailOtpService not available.")
                      .Build());
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            std::move(callback),
            base::unexpected(
                OneTimeTokenRetrievalError::kGmailOtpBackendApiNotAvailable)));
    return;
  }

  // If there is a pending request, its callback is superseded. We run the
  // previous callback with a default error so the old caller can gracefully
  // time out rather than hanging indefinitely.
  RecordActorOtpRetrieveOtpCallbackSuperseded(
      ActorOtpRetrieveOtpCallbackSuperseded::kRetrieveOtpStarted);
  if (retrieve_otp_callback_) {
    RecordActorOtpRetrieveOtpCallbackSuperseded(
        ActorOtpRetrieveOtpCallbackSuperseded::kCallbackSuperseded);
    journal_->Log(url, task_id_,
                  "ActorOneTimeTokenFillingServiceImpl::RetrieveOtp",
                  ::actor::JournalDetailsBuilder()
                      .Add("warning",
                           "Superseding previous pending RetrieveOtp callback.")
                      .Build());
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            std::move(retrieve_otp_callback_),
            base::unexpected(OneTimeTokenRetrievalError::kGmailOtpUnknown)));
  }

  retrieve_otp_callback_ = std::move(callback);
  retrieve_otp_predicted_type_ = predicted_otp_type;
  retrieve_otp_start_time_ = base::TimeTicks::Now();
  auto checker = std::make_unique<affiliations::DomainRelationChecker>(
      CHECK_DEREF(AffiliationServiceFactory::GetForProfile(profile_)));
  gmail_otp_retriever_ = one_time_tokens::GmailOtpRetriever::CreateAndStart(
      *service->GetBackend(), std::move(checker), otp_frame_origin,
      one_time_tokens::GmailOtpFlow::kActor,
      web_contents->GetPrimaryMainFrame()->GetPageUkmSourceId(),
      allow_psl_matching,
      base::BindOnce(&ActorOneTimeTokenFillingServiceImpl::OnOtpRetrieved,
                     weak_ptr_factory_.GetWeakPtr(), url));
}

void ActorOneTimeTokenFillingServiceImpl::OnOtpRetrieved(
    const GURL& url,
    base::expected<one_time_tokens::GmailOtpRetriever::Result,
                   OneTimeTokenRetrievalError> result) {
  gmail_otp_retriever_.reset();
  CHECK(retrieve_otp_callback_);

  if (!result.has_value()) {
    journal_->Log(url, task_id_,
                  "ActorOneTimeTokenFillingServiceImpl::OnOtpRetrieved",
                  ::actor::JournalDetailsBuilder()
                      .AddError("Failed to retrieve OTP from backend.")
                      .Add("error_code", result.error())
                      .Build());
    RecordActorOneTimeTokenFillingServiceRetrieveOtpOutcome(
        MapError(result.error()), retrieve_otp_predicted_type_);
    if (retrieve_otp_start_time_) {
      ActorOtpRetrieveOtpDurationOutcome outcome =
          ActorOtpRetrieveOtpDurationOutcome::kError;
      if (result.error() == OneTimeTokenRetrievalError::kSubscriptionExpired) {
        outcome = ActorOtpRetrieveOtpDurationOutcome::kTimeout;
      } else if (result.error() ==
                 OneTimeTokenRetrievalError::kGmailOtpSenderDomainMismatch) {
        outcome = ActorOtpRetrieveOtpDurationOutcome::kSenderDomainMismatch;
      }
      RecordActorOneTimeTokenFillingServiceRetrieveOtpDuration(
          base::TimeTicks::Now() - *retrieve_otp_start_time_, outcome);
      retrieve_otp_start_time_.reset();
    }
    std::move(retrieve_otp_callback_).Run(base::unexpected(result.error()));
    return;
  }

  journal_->Log(
      url, task_id_, "ActorOneTimeTokenFillingServiceImpl::OnOtpRetrieved",
      ::actor::JournalDetailsBuilder().Add("source", result->source).Build());
  RecordActorOneTimeTokenFillingServiceRetrieveOtpOutcome(
      result->source == one_time_tokens::GmailOtpRetriever::Source::kCache
          ? kSuccessCacheMatchFound
          : kSuccessReceivedMatchFound,
      retrieve_otp_predicted_type_);
  if (retrieve_otp_start_time_) {
    RecordActorOneTimeTokenFillingServiceRetrieveOtpDuration(
        base::TimeTicks::Now() - *retrieve_otp_start_time_,
        result->source == one_time_tokens::GmailOtpRetriever::Source::kCache
            ? ActorOtpRetrieveOtpDurationOutcome::kCacheMatch
            : ActorOtpRetrieveOtpDurationOutcome::kReceivedMatch);
    retrieve_otp_start_time_.reset();
  }
  // `GmailOtpRetriever` only returns tokens whose sender domain matched the
  // OTP frame origin, so `sender_address()` is always present for real Gmail
  // OTPs.
  std::move(retrieve_otp_callback_)
      .Run(RetrievedOtp{
          .value = result->token.value(),
          .sender_address = result->token.sender_address().value_or("")});
}

void ActorOneTimeTokenFillingServiceImpl::FillOtp(
    content::WebContents* web_contents,
    const std::vector<FieldGlobalId>& trigger_field_ids,
    const std::string& otp,
    base::OnceCallback<void(bool)> callback) {
  using enum ActorOneTimeTokenFillingServiceFillOtp;
  if (!web_contents) {
    RecordActorOneTimeTokenFillingServiceFillOtp(kNullTab);
    journal_->Log(
        GURL(), task_id_, "ActorOneTimeTokenFillingServiceImpl::FillOtp",
        ::actor::JournalDetailsBuilder().AddError("Null WebContents.").Build());
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), false));
    return;
  }

  const GURL url = web_contents->GetLastCommittedURL();

  journal_->Log(url, task_id_, "ActorOneTimeTokenFillingServiceImpl::FillOtp",
                ::actor::JournalDetailsBuilder()
                    .Add("trigger_field_count", trigger_field_ids.size())
                    .Add("otp_length", otp.size())
                    .Build());

  if (trigger_field_ids.empty()) {
    RecordActorOneTimeTokenFillingServiceFillOtp(kEmptyTriggerFieldIds);
    journal_->Log(url, task_id_, "ActorOneTimeTokenFillingServiceImpl::FillOtp",
                  ::actor::JournalDetailsBuilder()
                      .AddError("Empty trigger_field_ids.")
                      .Build());
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), false));
    return;
  }

  // ActorFillingObserver::Activate only supports one callback at a time. If
  // FillOtp is called while another filling operation is still in progress,
  // the previous callback would be overwritten and lost. Assuming the Actor
  // coordinates sequential usage, concurrent calls are unexpected.
  if (filling_observer_) {
    RecordActorOneTimeTokenFillingServiceFillOtp(kConcurrentCall);
    journal_->Log(url, task_id_, "ActorOneTimeTokenFillingServiceImpl::FillOtp",
                  ::actor::JournalDetailsBuilder()
                      .AddError("Concurrent filling operation in progress.")
                      .Build());
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), false));
    return;
  }

  // Get the BrowserAutofillManager associated with `web_contents`'s primary
  // main frame.
  base::expected<std::reference_wrapper<BrowserAutofillManager>,
                 ActorFormFillingError>
      maybe_manager = GetAutofillManager(*web_contents);
  if (!maybe_manager.has_value()) {
    RecordActorOneTimeTokenFillingServiceFillOtp(kNoAutofillManager);
    journal_->Log(url, task_id_, "ActorOneTimeTokenFillingServiceImpl::FillOtp",
                  ::actor::JournalDetailsBuilder()
                      .AddError("AutofillManager not available.")
                      .Build());
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), false));
    return;
  }
  BrowserAutofillManager& autofill_manager = maybe_manager.value();

  // We only use the first trigger field ID. This is based on the assumption
  // that all trigger fields belong to the same form. The actual mapping of the
  // OTP to potentially multiple fields is handled downstream by
  // `CreateFillDataForOtpSuggestion`, which examines the entire form structure.
  const FieldGlobalId& trigger_field_id = trigger_field_ids.front();

  // Find the cached form structure and field using the first trigger field ID.
  const FormStructure* const form_structure =
      autofill_manager.FindCachedFormById(trigger_field_id);
  if (!form_structure) {
    RecordActorOneTimeTokenFillingServiceFillOtp(kFormStructureNotFound);
    journal_->Log(url, task_id_, "ActorOneTimeTokenFillingServiceImpl::FillOtp",
                  ::actor::JournalDetailsBuilder()
                      .AddError("Form structure containing trigger field not "
                                "found in cache.")
                      .Add("trigger_field_id", trigger_field_id)
                      .Build());
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), false));
    return;
  }
  const AutofillField* const autofill_field =
      form_structure->GetFieldById(trigger_field_id);
  if (!autofill_field) {
    RecordActorOneTimeTokenFillingServiceFillOtp(kTriggerFieldNotFound);
    journal_->Log(url, task_id_, "ActorOneTimeTokenFillingServiceImpl::FillOtp",
                  ::actor::JournalDetailsBuilder()
                      .AddError("Trigger field not found in form structure.")
                      .Add("trigger_field_id", trigger_field_id)
                      .Build());
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), false));
    return;
  }

  // OTPs are sometimes split across multiple single-digit input fields.
  // `CreateFillDataForOtpSuggestion` maps the OTP value to the appropriate
  // fields in the form.
  OtpFillData otp_fill_data = CreateFillDataForOtpSuggestion(
      *form_structure, *autofill_field, base::UTF8ToUTF16(otp));

  if (otp_fill_data.empty()) {
    RecordActorOneTimeTokenFillingServiceFillOtp(kEmptyFillData);
    journal_->Log(url, task_id_, "ActorOneTimeTokenFillingServiceImpl::FillOtp",
                  ::actor::JournalDetailsBuilder()
                      .AddError("Generated OtpFillData is empty.")
                      .Build());
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), false));
    return;
  }

  // The `ActorFillingObserver` monitors the actual filling of fields in the
  // renderer and notifies the service when it completes or times out.
  // We have already verified that `!filling_observer_` holds true at the
  // entry of this method.
  filling_observer_ =
      std::make_unique<ActorFillingObserver>(autofill_manager.client());

  // Identify all fields that are expected to be filled to inform the observer.
  std::vector<FieldGlobalId> filled_field_ids = base::ToVector(
      otp_fill_data, [](const auto& pair) { return pair.first; });
  filling_observer_->ObserveNewFilling(filled_field_ids);

  // Trigger the filling operation through the Autofill manager.
  // TODO(crbug.com/561395976): Figure out if additional authentication can be
  // required here.
  const base::TimeTicks fill_start_time = base::TimeTicks::Now();
  autofill_manager.FillOrPreviewForm(
      mojom::ActionPersistence::kFill, form_structure->global_id(),
      trigger_field_id, FillingProduct::kOneTimePassword, &otp_fill_data,
      AutofillTriggerSource::kGlic, /*require_user_confirmation=*/false,
      /*blocked_fields=*/{});

  // Activate the observer and wait for completion.
  filling_observer_->Activate(base::BindOnce(
      [](base::WeakPtr<ActorOneTimeTokenFillingServiceImpl> service,
         const GURL& url, base::TimeTicks fill_start_time,
         base::OnceCallback<void(bool)> callback,
         base::expected<base::flat_map<FieldGlobalId, std::string>,
                        ActorFormFillingError> result) {
        if (service) {
          using enum ActorOneTimeTokenFillingServiceFillOtp;
          const base::TimeDelta duration =
              base::TimeTicks::Now() - fill_start_time;
          if (result.has_value()) {
            RecordActorOneTimeTokenFillingServiceFillOtpDuration(
                ActorOtpFillOtpDurationOutcome::kSuccess, duration);
            RecordActorOneTimeTokenFillingServiceFillOtp(kSuccess);
            service->journal_->Log(
                url, service->task_id_,
                "ActorOneTimeTokenFillingServiceImpl::FillOtp",
                ::actor::JournalDetailsBuilder()
                    .Add("filling_result", "Success")
                    .Build());
          } else {
            RecordActorOneTimeTokenFillingServiceFillOtpDuration(
                ActorOtpFillOtpDurationOutcome::kError, duration);
            RecordActorOneTimeTokenFillingServiceFillOtp(kError);
            service->journal_->Log(
                url, service->task_id_,
                "ActorOneTimeTokenFillingServiceImpl::FillOtp",
                ::actor::JournalDetailsBuilder()
                    .AddError(result.error())
                    .Build());
          }

          // Once the filling operation completes or times out, we must reset
          // the observer to clear the busy state so subsequent OTP filling
          // requests can proceed. We use `DeleteSoon` to destroy the observer
          // asynchronously after this callback completes to avoid potential
          // self-deletion/lifetime issues if the callback is triggered
          // synchronously (leaving the observer in the call stack).
          if (service->filling_observer_) {
            base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(
                FROM_HERE, std::move(service->filling_observer_));
          }
        }
        std::move(callback).Run(result.has_value());
      },
      weak_ptr_factory_.GetWeakPtr(), url, fill_start_time,
      std::move(callback)));
}

FormFillingContextValidationResult
ActorOneTimeTokenFillingServiceImpl::ValidateFormFillingContext(
    content::WebContents* web_contents,
    base::span<const FieldGlobalId> trigger_field_ids) const {
  using enum FormFillingContextValidationResult;
  if (trigger_field_ids.empty()) {
    return kEmptyTriggerFieldIds;
  }
  if (!web_contents) {
    return kTabNotAvailable;
  }

  const security_state::SecurityLevel security_level =
      chrome_security_state::GetCommittedSecurityLevel(web_contents);
  content::NavigationEntry* const entry =
      web_contents->GetController().GetLastCommittedEntry();

  // Verify that the page in `web_contents` is loaded over cryptographic HTTPS
  // and has a valid certificate without mixed content.
  if (!entry || entry->GetPageType() != content::PAGE_TYPE_NORMAL ||
      !entry->GetURL().SchemeIsCryptographic() ||
      !security_state::IsSslCertificateValid(security_level)) {
    return kInsecurePage;
  }

  base::expected<std::reference_wrapper<BrowserAutofillManager>,
                 ActorFormFillingError>
      maybe_manager = GetAutofillManager(*web_contents);
  if (!maybe_manager.has_value()) {
    return kNoAutofillManager;
  }
  BrowserAutofillManager& autofill_manager = maybe_manager.value();

  // Find `form_structure` in `autofill_manager` using the first ID in
  // `trigger_field_ids`.
  const FormStructure* const form_structure =
      autofill_manager.FindCachedFormById(trigger_field_ids.front());
  if (!form_structure) {
    return kFormStructureNotFound;
  }

  const AutofillField* const trigger_field =
      form_structure->GetFieldById(trigger_field_ids.front());
  if (!trigger_field) {
    return kTriggerFieldNotFound;
  }

  // Ensure `form_structure` does not submit to an insecure mixed content
  // action.
  if (IsFormMixedContent(autofill_manager.client(), *form_structure)) {
    return kMixedContentFormAction;
  }

  // Ensure all OTP fields in a multi-field OTP form share the same origin.
  if (std::ranges::any_of(form_structure->fields(), [&](const auto& field) {
        return field->Type().GetTypes().contains(ONE_TIME_CODE) &&
               field->origin() != trigger_field->origin();
      })) {
    return kOtpFieldsFromDifferentOrigins;
  }

  // Validate frame and origin security for all trigger fields.
  content::RenderFrameHost* main_rfh = web_contents->GetPrimaryMainFrame();
  if (!main_rfh) {
    return kTabNotAvailable;
  }
  const url::Origin& main_frame_origin = main_rfh->GetLastCommittedOrigin();

  for (const FieldGlobalId& field_id : trigger_field_ids) {
    content::RenderFrameHost* rfh = autofill::FindRenderFrameHostByToken(
        *web_contents, field_id.frame_token);
    if (!rfh) {
      return kFrameNotFound;
    }
    if (!IsValidFrameAndOriginToFill(rfh, main_frame_origin)) {
      return kInvalidFrameOrOrigin;
    }
  }

  return kSecure;
}

void ActorOneTimeTokenFillingServiceImpl::OnBackendLogMessage(
    std::string_view message) {
  journal_->Log(
      GURL(), task_id_,
      "ActorOneTimeTokenFillingServiceImpl::OneTimeTokenServiceLog",
      ::actor::JournalDetailsBuilder().Add("message", message).Build());
}

void ActorOneTimeTokenFillingServiceImpl::FetchUserDataProcessingConsent(
    FetchUserDataProcessingConsentCallback callback) {
  one_time_tokens::GmailOtpBackend* backend =
      GmailOtpBackendFactory::GetForProfile(profile_);
  if (!backend) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), std::nullopt));
    return;
  }
  backend->FetchUserDataProcessingConsent(std::move(callback));
}

base::WeakPtr<ActorOneTimeTokenFillingService>
ActorOneTimeTokenFillingServiceImpl::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

}  // namespace autofill
