// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/policy/reporting/metrics_reporting/class_tools/class_tools_session_events_observer.h"

#include <cstdint>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "chrome/browser/ash/boca/boca_manager.h"
#include "chrome/browser/ash/boca/boca_manager_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chromeos/ash/components/boca/boca_role_util.h"
#include "chromeos/ash/components/boca/proto/session.pb.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/login/session/session_termination_manager.h"
#include "components/session_manager/core/session_manager.h"
#include "components/session_manager/core/session_manager_observer.h"
#include "components/user_manager/user.h"

namespace reporting {
namespace {

bool IsSessionActive(const ::boca::Session* session) {
  return session && !session->session_id().empty() &&
         session->session_state() == ::boca::Session::ACTIVE;
}

int64_t ToMilliseconds(int64_t seconds, int32_t nanos) {
  return (base::Seconds(seconds) + base::Nanoseconds(nanos)).InMilliseconds();
}

// Waits for the user session to start, which is when Class Tools creates its
// `BocaManager`, watches for sign-out, and tracks the profile's lifetime so the
// observer stops observing before the Boca session manager is destroyed.
class DelegateImpl : public ClassToolsSessionEventsObserver::Delegate,
                     public ::session_manager::SessionManagerObserver,
                     public ::ash::SessionTerminationManager::Observer,
                     public ProfileObserver {
 public:
  explicit DelegateImpl(Profile* profile) : profile_(profile) {
    profile_observation_.Observe(profile);
    if (auto* const termination_manager =
            ::ash::SessionTerminationManager::Get()) {
      sign_out_observation_.Observe(termination_manager);
    }
  }
  DelegateImpl(const DelegateImpl&) = delete;
  DelegateImpl& operator=(const DelegateImpl&) = delete;
  ~DelegateImpl() override = default;

  // ClassToolsSessionEventsObserver::Delegate:
  void GetBocaSessionManagerWhenReady(
      BocaSessionManagerCallback callback) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    auto* const user_session_manager = ::session_manager::SessionManager::Get();
    if (!profile_ || !user_session_manager) {
      std::move(callback).Run(nullptr);
      return;
    }
    if (user_session_manager->IsSessionStarted()) {
      std::move(callback).Run(GetBocaSessionManager());
      return;
    }
    pending_callback_ = std::move(callback);
    user_session_observation_.Observe(user_session_manager);
  }

  void SetOnProfileWillBeDestroyedCallback(
      base::OnceClosure callback) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    on_profile_will_be_destroyed_ = std::move(callback);
  }

  void SetOnSignOutCallback(base::OnceClosure callback) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    on_sign_out_ = std::move(callback);
  }

  // ::session_manager::SessionManagerObserver:
  void OnUserSessionStarted(bool is_primary_user) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    // Class Tools creates the `BocaManager` when the user session starts. This
    // may run first, in which case `GetForProfile` creates it.
    user_session_observation_.Reset();
    if (pending_callback_) {
      std::move(pending_callback_).Run(GetBocaSessionManager());
    }
  }

  // ::ash::SessionTerminationManager::Observer:
  // `OnSessionWillBeTerminated()` and `OnAppTerminating()` each miss some
  // sign-outs, so both run `OnSignOut()`, which acts on whichever comes first.

  // Fires when the user session is about to end, but not when the user signs
  // out with an update pending.
  void OnSessionWillBeTerminated() override { OnSignOut(); }

  // Fires when Chrome is about to exit, including when the user signs out with
  // an update pending.
  void OnAppTerminating() override { OnSignOut(); }

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    // Keyed services, including the `BocaManager`, shut down after this.
    profile_observation_.Reset();
    user_session_observation_.Reset();
    sign_out_observation_.Reset();
    on_sign_out_.Reset();
    pending_callback_.Reset();
    profile_ = nullptr;
    if (on_profile_will_be_destroyed_) {
      std::move(on_profile_will_be_destroyed_).Run();
    }
  }

 private:
  void OnSignOut() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    sign_out_observation_.Reset();
    user_session_observation_.Reset();
    pending_callback_.Reset();
    if (on_sign_out_) {
      std::move(on_sign_out_).Run();
    }
  }

  ::ash::boca::BocaSessionManager* GetBocaSessionManager() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    const user_manager::User* const user =
        ::ash::BrowserContextHelper::Get()->GetUserByBrowserContext(profile_);
    // `BocaManagerFactory` CHECKs that Class Tools is enabled, so check first.
    if (!user || !::ash::boca_util::IsEnabled(user) ||
        !::ash::boca_util::IsConsumer(user)) {
      return nullptr;
    }
    ::ash::BocaManager* const boca_manager =
        ::ash::BocaManagerFactory::GetForProfile(profile_);
    return boca_manager ? boca_manager->GetBocaSessionManager() : nullptr;
  }

  SEQUENCE_CHECKER(sequence_checker_);

  raw_ptr<Profile> profile_ GUARDED_BY_CONTEXT(sequence_checker_);
  BocaSessionManagerCallback pending_callback_
      GUARDED_BY_CONTEXT(sequence_checker_);
  base::OnceClosure on_profile_will_be_destroyed_
      GUARDED_BY_CONTEXT(sequence_checker_);
  base::OnceClosure on_sign_out_ GUARDED_BY_CONTEXT(sequence_checker_);

  base::ScopedObservation<::session_manager::SessionManager,
                          ::session_manager::SessionManagerObserver>
      user_session_observation_ GUARDED_BY_CONTEXT(sequence_checker_){this};
  base::ScopedObservation<::ash::SessionTerminationManager,
                          ::ash::SessionTerminationManager::Observer>
      sign_out_observation_ GUARDED_BY_CONTEXT(sequence_checker_){this};
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_
      GUARDED_BY_CONTEXT(sequence_checker_){this};
};

}  // namespace

// static
std::unique_ptr<ClassToolsSessionEventsObserver>
ClassToolsSessionEventsObserver::CreateForProfile(Profile* profile) {
  CHECK(profile);
  return base::WrapUnique(new ClassToolsSessionEventsObserver(
      std::make_unique<DelegateImpl>(profile)));
}

// static
std::unique_ptr<ClassToolsSessionEventsObserver>
ClassToolsSessionEventsObserver::CreateForTesting(
    std::unique_ptr<Delegate> delegate) {
  return base::WrapUnique(
      new ClassToolsSessionEventsObserver(std::move(delegate)));
}

ClassToolsSessionEventsObserver::ClassToolsSessionEventsObserver(
    std::unique_ptr<Delegate> delegate)
    : delegate_(std::move(delegate)) {
  CHECK(delegate_);
  delegate_->SetOnProfileWillBeDestroyedCallback(
      base::BindOnce(&ClassToolsSessionEventsObserver::StopObserving,
                     weak_ptr_factory_.GetWeakPtr()));
  delegate_->SetOnSignOutCallback(
      base::BindOnce(&ClassToolsSessionEventsObserver::OnSignOut,
                     weak_ptr_factory_.GetWeakPtr()));
}

ClassToolsSessionEventsObserver::~ClassToolsSessionEventsObserver() = default;

void ClassToolsSessionEventsObserver::SetOnEventObservedCallback(
    MetricRepeatingCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!on_metric_observed_) << "Observer callback already set";
  on_metric_observed_ = std::move(callback);
}

void ClassToolsSessionEventsObserver::SetReportingEnabled(bool is_enabled) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  is_reporting_enabled_ = is_enabled;
  if (is_stopped_) {
    return;
  }
  if (is_reporting_enabled_ && !requested_boca_session_manager_) {
    // Only look up Class Tools once reporting is enabled, so the policy being
    // off has no effect on Class Tools at all.
    requested_boca_session_manager_ = true;
    delegate_->GetBocaSessionManagerWhenReady(base::BindOnce(
        &ClassToolsSessionEventsObserver::OnBocaSessionManagerReady,
        weak_ptr_factory_.GetWeakPtr()));
    return;
  }
  UpdateObservation();
}

void ClassToolsSessionEventsObserver::OnSessionStarted(
    const std::string& session_id,
    const ::boca::UserIdentity& producer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // The Boca session manager sets its current session to the started session
  // before notifying observers.
  const ::boca::Session* const session =
      boca_session_manager_ ? boca_session_manager_->GetCurrentSession()
                            : nullptr;
  if (!session || session->session_id() != session_id) {
    DVLOG(1) << "Started Class Tools session isn't the current session";
    return;
  }
  ReportSessionStarted(*session);
}

void ClassToolsSessionEventsObserver::OnSessionEnded(
    const std::string& session_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // The Boca session manager moves the ended session to its previous session
  // before notifying observers.
  const ::boca::Session* const session =
      boca_session_manager_ ? boca_session_manager_->GetPreviousSession()
                            : nullptr;
  if (!session || session->session_id() != session_id) {
    DVLOG(1) << "Ended Class Tools session isn't the previous session";
    return;
  }
  ReportSessionEnded(*session, ClassToolsSessionData::END_REASON_SESSION_ENDED);
}

void ClassToolsSessionEventsObserver::OnBocaSessionManagerReady(
    ::ash::boca::BocaSessionManager* boca_session_manager) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_stopped_) {
    return;
  }
  if (!boca_session_manager) {
    DVLOG(1) << "Class Tools isn't enabled for this user as a student";
    return;
  }
  boca_session_manager_ = boca_session_manager;
  UpdateObservation();
}

void ClassToolsSessionEventsObserver::StopObserving() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  is_stopped_ = true;
  observation_.Reset();
  boca_session_manager_ = nullptr;
}

void ClassToolsSessionEventsObserver::OnSignOut() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Class Tools doesn't end the session when the student signs out, so report
  // the end here, like usage reporting sends what it has at sign-out.
  if (observation_.IsObserving()) {
    const ::boca::Session* const session =
        boca_session_manager_->GetCurrentSession();
    if (IsSessionActive(session)) {
      ReportSessionEnded(*session,
                         ClassToolsSessionData::END_REASON_USER_SIGNED_OUT);
    }
  }
  // Nothing more is reported for this user session.
  StopObserving();
}

void ClassToolsSessionEventsObserver::UpdateObservation() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!boca_session_manager_) {
    return;
  }
  if (!is_reporting_enabled_) {
    observation_.Reset();
    return;
  }
  if (observation_.IsObserving()) {
    return;
  }
  observation_.Observe(boca_session_manager_.get());
  const ::boca::Session* const session =
      boca_session_manager_->GetCurrentSession();
  if (IsSessionActive(session)) {
    ReportSessionStarted(*session);
  }
}

void ClassToolsSessionEventsObserver::ReportSessionStarted(
    const ::boca::Session& session) {
  ReportSessionEvent(MetricEventType::CLASS_TOOLS_SESSION_STARTED, session,
                     ClassToolsSessionData::END_REASON_UNSPECIFIED);
}

void ClassToolsSessionEventsObserver::ReportSessionEnded(
    const ::boca::Session& session,
    ClassToolsSessionData::EndReason end_reason) {
  ReportSessionEvent(MetricEventType::CLASS_TOOLS_SESSION_ENDED, session,
                     end_reason);
}

void ClassToolsSessionEventsObserver::ReportSessionEvent(
    MetricEventType event_type,
    const ::boca::Session& session,
    ClassToolsSessionData::EndReason end_reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!on_metric_observed_) {
    return;
  }
  MetricData metric_data;
  metric_data.mutable_event_data()->set_type(event_type);
  ClassToolsSessionData* const session_data =
      metric_data.mutable_telemetry_data()->mutable_class_tools_session_data();
  session_data->set_session_id(session.session_id());
  if (session.has_start_time()) {
    session_data->set_session_start_time_ms(ToMilliseconds(
        session.start_time().seconds(), session.start_time().nanos()));
  }
  if (session.has_duration()) {
    session_data->set_scheduled_duration_ms(ToMilliseconds(
        session.duration().seconds(), session.duration().nanos()));
  }
  if (end_reason != ClassToolsSessionData::END_REASON_UNSPECIFIED) {
    session_data->set_end_reason(end_reason);
  }
  on_metric_observed_.Run(std::move(metric_data));
}

}  // namespace reporting
