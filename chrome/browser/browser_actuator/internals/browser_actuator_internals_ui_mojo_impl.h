// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_INTERNALS_BROWSER_ACTUATOR_INTERNALS_UI_MOJO_IMPL_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_INTERNALS_BROWSER_ACTUATOR_INTERNALS_UI_MOJO_IMPL_H_

#include <memory>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/browser_actuator/internals/browser_actuator_internals.mojom.h"
#include "chrome/browser/browser_actuator/internals/task_ingress_internals_controller.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

class Profile;

namespace content {
class WebContents;
}  // namespace content

namespace stream_transport {
class ClientSessionStartRecorder;
class SessionStreamRecorderFactory;
class TransportService;
}  // namespace stream_transport

namespace browser_actuator {

// Mojo implementation of
// browser_actuator_internals::mojom::BrowserActuatorInternalsUI.
class BrowserActuatorInternalsUIMojoImpl
    : public browser_actuator_internals::mojom::BrowserActuatorInternalsUI {
 public:
  // `profile` and `web_contents` may be null in tests. When non-null, they
  // must outlive this object.
  BrowserActuatorInternalsUIMojoImpl(
      mojo::PendingReceiver<
          browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
          receiver,
      mojo::PendingRemote<
          browser_actuator_internals::mojom::BrowserActuatorInternalsPage>
          page,
      Profile* profile, content::WebContents* web_contents,
      TaskIngressInternalsController::ClientFactory client_factory = {});
  BrowserActuatorInternalsUIMojoImpl(
      const BrowserActuatorInternalsUIMojoImpl&) = delete;
  BrowserActuatorInternalsUIMojoImpl& operator=(
      const BrowserActuatorInternalsUIMojoImpl&) = delete;
  ~BrowserActuatorInternalsUIMojoImpl() override;

  // browser_actuator_internals::mojom::BrowserActuatorInternalsUI:
  void GetSessionHistory(GetSessionHistoryCallback callback) override;
  void GetClientSessionStarts(
      GetClientSessionStartsCallback callback) override;
  void ExportSessionHistory(const std::vector<std::string>& session_ids,
                            ExportSessionHistoryCallback callback) override;
  void ShowActorTaskUi() override;
  void HideActorTaskUi() override;
  void GetTaskIngressState(GetTaskIngressStateCallback callback) override;
  void StartTaskIngress(
      browser_actuator_internals::mojom::StartTaskIngressRequestPtr request,
      StartTaskIngressCallback callback) override;
  void CancelTaskIngress(CancelTaskIngressCallback callback) override;

 private:
  stream_transport::TransportService* GetTransportService();
  const stream_transport::SessionStreamRecorderFactory* GetRecorderFactory();
  const stream_transport::ClientSessionStartRecorder*
  GetClientSessionStartRecorder();
  void OnTaskIngressStatusChanged(
      browser_actuator_internals::mojom::TaskIngressStatusSnapshotPtr status);

  // Outlives this object; the WebContents is destroyed before the Profile.
  raw_ptr<Profile> profile_;

  // The `WebContents` that hosts the page. It outlives this object because it
  // indirectly owns the `RenderFrameHost` that owns the `content::WebUI`, which
  // owns `BrowserActuatorInternalsUI`, which owns this object. May be null in
  // tests.
  raw_ptr<content::WebContents> web_contents_;

  mojo::Receiver<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      receiver_;
  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsPage>
      page_;
  std::unique_ptr<TaskIngressInternalsController> task_ingress_controller_;
};

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_INTERNALS_BROWSER_ACTUATOR_INTERNALS_UI_MOJO_IMPL_H_
