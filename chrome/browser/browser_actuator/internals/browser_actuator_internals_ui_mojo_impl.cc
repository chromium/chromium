// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/internals/browser_actuator_internals_ui_mojo_impl.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/browser_actuator/internals/actor_task_ui_helper.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/stream_transport/transport_service_factory.h"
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
        browser_actuator_internals::mojom::BrowserActuatorInternalsUI> receiver,
    mojo::PendingRemote<
        browser_actuator_internals::mojom::BrowserActuatorInternalsPage> page,
    Profile* profile,
    content::WebContents* web_contents)
    : profile_(profile),
      web_contents_(web_contents),
      receiver_(this, std::move(receiver)),
      page_(std::move(page)) {}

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

const stream_transport::SessionStreamRecorderFactory*
BrowserActuatorInternalsUIMojoImpl::GetRecorderFactory() const {
  stream_transport::TransportService* transport_service =
      profile_
          ? stream_transport::TransportServiceFactory::GetForProfile(profile_)
          : nullptr;
  return transport_service ? transport_service->GetStreamRecorderFactory()
                           : nullptr;
}

}  // namespace browser_actuator
