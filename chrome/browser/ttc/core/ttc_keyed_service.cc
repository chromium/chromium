// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/ttc_keyed_service.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_enterprise_policy_checker.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/ui/noop_actor_ui_state_manager.h"
#include "chrome/browser/ttc/app/public/audio_controller.h"
#include "chrome/browser/ttc/app/public/make_conversation.h"
#include "chrome/browser/ttc/core/journal_trace_saver.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/session_journal_impl.h"
#include "chrome/browser/ttc/core/session_view.h"
#include "chrome/browser/ttc/core/ttc_keyed_service_factory.h"
#include "components/ttc/app/public/conversation.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ttc/android/session_view_android.h"
#else
#include "chrome/browser/ttc/core/session_view_impl.h"
#endif

namespace ttc {

namespace {

// The service whose session is active, if any. Only one session runs at a time
// in the whole browser, across all profiles.
base::WeakPtr<TtcKeyedService>& ServiceWithActiveSession() {
  static base::NoDestructor<base::WeakPtr<TtcKeyedService>> service;
  return *service;
}

}  // namespace

// static
TtcKeyedService* TtcKeyedService::Get(content::BrowserContext* context) {
  return TtcKeyedServiceFactory::GetTtcKeyedService(context);
}

TtcKeyedService::TtcKeyedService(Profile* profile,
                                 ConversationFactory conversation_factory)
    : profile_(profile),
      conversation_factory_(std::move(conversation_factory)),
      enterprise_policy_checker_(
          profile_
              ? std::make_unique<actor::ActorEnterprisePolicyChecker>(profile_)
              : nullptr),
      actor_ui_state_manager_(
          std::make_unique<actor::ui::NoOpActorUiStateManager>()) {}

TtcKeyedService::~TtcKeyedService() = default;

SessionControllerImpl* TtcKeyedService::session_controller() {
  return session_controller_.get();
}

PointerTracker* TtcKeyedService::GetPointerTracker(
    base::PassKey<TtcEvalHarness>) {
  return session_controller_ ? session_controller_->pointer_tracker() : nullptr;
}

SessionLifecycle TtcKeyedService::GetSessionLifecycle() const {
  return session_controller_ ? session_controller_->GetSessionLifecycle()
                             : SessionLifecycle::kFinished;
}

bool TtcKeyedService::SetMicMuted(bool muted) {
  return session_controller_ && session_controller_->SetMicMuted(muted);
}

bool TtcKeyedService::IsMicMuted() const {
  return session_controller_ && session_controller_->IsMicMuted();
}

Speaker TtcKeyedService::GetSpeaker() const {
  return session_controller_ ? session_controller_->GetSpeaker()
                             : Speaker::kIdle;
}

bool TtcKeyedService::CanSaveActiveSessionDebugTrace() const {
  return session_controller_ && session_controller_->CanSaveDebugTrace();
}

void TtcKeyedService::SaveActiveSessionDebugTrace() {
  if (CanSaveActiveSessionDebugTrace()) {
    session_controller_->SaveDebugTrace();
  }
}

const actor::EnterprisePolicyChecker*
TtcKeyedService::enterprise_policy_checker() const {
  return enterprise_policy_checker_.get();
}

void TtcKeyedService::SetEnterprisePolicyCheckerForTesting(
    std::unique_ptr<actor::EnterprisePolicyChecker> checker) {
  CHECK(!is_session_active());
  enterprise_policy_checker_ = std::move(checker);
}

void TtcKeyedService::Shutdown() {
  EndSession();
  journal_trace_saver_.reset();
  // Drop platform bridges (e.g. the Android JNI counterpart) now, during
  // KeyedService shutdown, rather than in the destructor, so nothing can reach
  // this service through them once it has shut down.
  ClearAllUserData();
}

bool TtcKeyedService::IsEnabled() const {
  // TODO(b/555805204): Integrate Enterprise policy. For now return true as
  // the KeyedService exists.
  return true;
}

ServiceState TtcKeyedService::GetState() const {
  if (!IsEnabled()) {
    return ServiceState::kProfileIneligible;
  }
  return is_session_active() ? ServiceState::kSessionActive
                             : ServiceState::kSessionInactive;
}

void TtcKeyedService::StartSession(
    std::unique_ptr<AudioController> audio_controller) {
  CHECK(IsEnabled());
  CHECK(!session_controller_);
  // The user asked for a session in this profile, so it replaces the session
  // that another profile has.
  if (TtcKeyedService* other_service = ServiceWithActiveSession().get()) {
    other_service->EndSession();
  }
  ServiceWithActiveSession() = GetWeakPtr();
  session_controller_ = std::make_unique<SessionControllerImpl>(
      *this, std::move(audio_controller));
  state_changed_callbacks_.Notify(GetState());
}

void TtcKeyedService::EndSession() {
  if (!is_session_active()) {
    return;
  }
  CHECK_EQ(ServiceWithActiveSession().get(), this);
  ServiceWithActiveSession().reset();
  session_controller_.reset();
  state_changed_callbacks_.Notify(GetState());
}

base::CallbackListSubscription TtcKeyedService::RegisterStateChangedCallback(
    base::RepeatingCallback<void(ServiceState)> callback) {
  return state_changed_callbacks_.Add(std::move(callback));
}

std::unique_ptr<SessionView> TtcKeyedService::MakeSessionView(
    base::PassKey<SessionControllerImpl>,
    SessionViewDelegate& delegate) {
#if BUILDFLAG(IS_ANDROID)
  return std::make_unique<SessionViewAndroid>(delegate);
#else
  return std::make_unique<SessionViewImpl>(delegate);
#endif
}

void TtcKeyedService::SaveDebugTrace(base::PassKey<SessionControllerImpl>,
                                     content::WebContents* web_contents,
                                     BrowserWindowInterface* browser,
                                     SessionJournalImpl& journal) {
  CHECK(profile_);
  // Created when first needed: whether a session keeps its journal in memory
  // can change after this service is created.
  if (!journal_trace_saver_) {
    journal_trace_saver_ = std::make_unique<JournalTraceSaver>();
  }
  journal_trace_saver_->SaveDebugTrace(web_contents, browser, journal);
}

std::unique_ptr<Conversation> TtcKeyedService::MakeConversation(
    base::PassKey<SessionControllerImpl>,
    SessionController& session_controller,
    std::unique_ptr<AudioController> audio_controller) {
  std::unique_ptr<Conversation> conversation =
      conversation_factory_
          ? conversation_factory_.Run(session_controller,
                                      std::move(audio_controller))
          : MakeConversationImpl(session_controller,
                                 std::move(audio_controller));
  CHECK(conversation);
  return conversation;
}

actor::ui::ActorUiStateManagerInterface&
TtcKeyedService::actor_ui_state_manager() {
  return CHECK_DEREF(actor_ui_state_manager_.get());
}

base::WeakPtr<TtcKeyedService> TtcKeyedService::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

}  // namespace ttc
