// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/internals/browser_actuator_internals_ui_mojo_impl.h"

#include <cstddef>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/functional/bind.h"
#include "base/types/expected.h"
#include "chrome/browser/browser_actuator/internals/actor_task_ui_helper.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/stream_transport/transport_service_factory.h"
#include "components/stream_transport/internal/client_session_start_recorder.h"
#include "components/stream_transport/internal/session_stream_recorder.h"
#include "components/stream_transport/public/transport_service.h"

namespace browser_actuator {

namespace {
// The page shows the newest events for each session. A session has no event
// limit in the recorder, so the reply is capped here to keep the Mojo message
// small. The true count travels in `total_events`.
constexpr size_t kMaxEventsPerSession = 500;
// One payload can carry a screenshot, so a single message is also capped.
constexpr size_t kMaxMessageBytes = 8 * 1024;
}  // namespace

BrowserActuatorInternalsUIMojoImpl::BrowserActuatorInternalsUIMojoImpl(
    mojo::PendingReceiver<
        browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
        receiver,
    mojo::PendingRemote<
        browser_actuator_internals::mojom::BrowserActuatorInternalsPage>
        page,
    Profile* profile, content::WebContents* web_contents,
    TaskIngressInternalsController::ClientFactory client_factory)
    : profile_(profile),
      web_contents_(web_contents),
      receiver_(this, std::move(receiver)),
      page_(std::move(page)),
      // TODO(crbug.com/592417125): Move `TaskIngressInternalsController` to a
      // profile-scoped owner with observers; currently each internals tab owns
      // its own controller, so reloading/closing the tab aborts
      // `active_client_` and a second tab has its own idle single-active-task
      // guard.
      // TODO(crbug.com/592871994): Extend `BrowserActuatorInternalsPage` push
      // observation to recorded session history as well.
      task_ingress_controller_(
          client_factory
              ? std::make_unique<TaskIngressInternalsController>(
                    std::move(client_factory),
                    base::BindRepeating(&BrowserActuatorInternalsUIMojoImpl::
                                            OnTaskIngressStatusChanged,
                                        base::Unretained(this)))
              : std::make_unique<TaskIngressInternalsController>(
                    profile_,
                    base::BindRepeating(&BrowserActuatorInternalsUIMojoImpl::
                                            OnTaskIngressStatusChanged,
                                        base::Unretained(this)))) {}

BrowserActuatorInternalsUIMojoImpl::~BrowserActuatorInternalsUIMojoImpl() =
    default;

void BrowserActuatorInternalsUIMojoImpl::GetSessionHistory(
    GetSessionHistoryCallback callback) {
  const stream_transport::SessionStreamRecorderFactory* recorder_factory =
      GetRecorderFactory();
  if (!recorder_factory) {
    // No service (feature off, or a non-regular profile), or the internals
    // feature did not install the recorder.
    std::move(callback).Run({});
    return;
  }

  // `SessionSnapshot` is typemapped to `mojom::SessionSummary`; see
  // browser_actuator_internals_mojom_traits.h.
  std::move(callback).Run(
      recorder_factory->GetAllSessions(kMaxEventsPerSession, kMaxMessageBytes));
}

void BrowserActuatorInternalsUIMojoImpl::GetClientSessionStarts(
    GetClientSessionStartsCallback callback) {
  const stream_transport::ClientSessionStartRecorder* start_recorder =
      GetClientSessionStartRecorder();
  if (!start_recorder) {
    std::move(callback).Run({});
    return;
  }

  // `ClientSessionStartSnapshot` is typemapped to
  // `mojom::ClientSessionStartSummary`; see
  // browser_actuator_internals_mojom_traits.h.
  std::move(callback).Run(start_recorder->GetAllStarts(kMaxMessageBytes));
}

void BrowserActuatorInternalsUIMojoImpl::ExportSessionHistory(
    const std::vector<std::string>& session_ids,
    ExportSessionHistoryCallback callback) {
  const stream_transport::SessionStreamRecorderFactory* recorder_factory =
      GetRecorderFactory();
  if (!recorder_factory) {
    std::move(callback).Run("");
    return;
  }

  std::move(callback).Run(recorder_factory->ExportSessionsAsJson(session_ids));
}

void BrowserActuatorInternalsUIMojoImpl::ShowActorTaskUi() {
  browser_actuator::ShowActorTaskUi(web_contents_);
}

void BrowserActuatorInternalsUIMojoImpl::HideActorTaskUi() {
  browser_actuator::HideActorTaskUi(web_contents_);
}

void BrowserActuatorInternalsUIMojoImpl::GetTaskIngressState(
    GetTaskIngressStateCallback callback) {
  if (!task_ingress_controller_->IsAvailable()) {
    std::move(callback).Run(nullptr);
    return;
  }
  std::move(callback).Run(task_ingress_controller_->GetSnapshot());
}

void BrowserActuatorInternalsUIMojoImpl::StartTaskIngress(
    browser_actuator_internals::mojom::StartTaskIngressRequestPtr request,
    StartTaskIngressCallback callback) {
  base::expected<void, std::string> result =
      task_ingress_controller_->StartTask(std::move(request));
  if (result.has_value()) {
    std::move(callback).Run(std::monostate());
  } else {
    std::move(callback).Run(base::unexpected(std::move(result).error()));
  }
}

void BrowserActuatorInternalsUIMojoImpl::CancelTaskIngress(
    CancelTaskIngressCallback callback) {
  task_ingress_controller_->CancelTask();
  std::move(callback).Run();
}

stream_transport::TransportService*
BrowserActuatorInternalsUIMojoImpl::GetTransportService() {
  return profile_
             ? stream_transport::TransportServiceFactory::GetForProfile(
                   profile_)
             : nullptr;
}

const stream_transport::SessionStreamRecorderFactory*
BrowserActuatorInternalsUIMojoImpl::GetRecorderFactory() {
  stream_transport::TransportService* transport_service = GetTransportService();
  return transport_service ? transport_service->GetStreamRecorderFactory()
                           : nullptr;
}

const stream_transport::ClientSessionStartRecorder*
BrowserActuatorInternalsUIMojoImpl::GetClientSessionStartRecorder() {
  stream_transport::TransportService* transport_service = GetTransportService();
  return transport_service ? transport_service->GetClientSessionStartRecorder()
                           : nullptr;
}

void BrowserActuatorInternalsUIMojoImpl::OnTaskIngressStatusChanged(
    browser_actuator_internals::mojom::TaskIngressStatusSnapshotPtr status) {
  if (page_.is_bound()) {
    page_->OnTaskIngressStatusChanged(std::move(status));
  }
}

}  // namespace browser_actuator
