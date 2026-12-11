// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_DEBUG_TTC_DEBUG_PAGE_HANDLER_H_
#define CHROME_BROWSER_TTC_DEBUG_TTC_DEBUG_PAGE_HANDLER_H_

#include "base/callback_list.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ttc/debug/ttc_debug.mojom.h"
#include "chrome/browser/ttc/debug/ttc_debug_session.h"
#include "chrome/browser/ttc/debug/ttc_debug_tools_service.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

namespace ttc {

// Serves the debug data of the current (or last) TTC session to
// chrome://ttc-internals.
class TtcDebugPageHandler : public ttc_debug::mojom::PageHandler {
 public:
  TtcDebugPageHandler(
      TtcDebugToolsService& service,
      mojo::PendingRemote<ttc_debug::mojom::Page> page,
      mojo::PendingReceiver<ttc_debug::mojom::PageHandler> receiver);
  TtcDebugPageHandler(const TtcDebugPageHandler&) = delete;
  TtcDebugPageHandler& operator=(const TtcDebugPageHandler&) = delete;
  ~TtcDebugPageHandler() override;

  // Conversions to the mojom types. Public so that helpers in the .cc file can
  // use them.
  static ttc_debug::mojom::SnapshotPtr ToMojo(
      const TtcDebugSession::Snapshot& snapshot);
  static ttc_debug::mojom::TimelineEventPtr ToMojo(
      const TtcDebugSession::TimelineEvent& event);
  static ttc_debug::mojom::TurnPtr ToMojo(const TtcDebugSession::Turn& turn);
  static ttc_debug::mojom::IssuePtr ToMojo(const TtcDebugSession::Issue& issue);

  // ttc_debug::mojom::PageHandler:
  void RequestState() override;
  void GetAudio(ttc_debug::mojom::AudioStream stream,
                ttc_debug::mojom::AudioSegmentPtr range,
                GetAudioCallback callback) override;
  void GetAudioSegments(ttc_debug::mojom::AudioStream stream,
                        GetAudioSegmentsCallback callback) override;
  void ExportSession(ExportSessionCallback callback) override;

 private:
  // Returns the session to serve, or null if there is none.
  TtcDebugSession* GetSession();
  // Sends the page an update of the service's current session.
  void OnDebugUpdate(const TtcDebugSession::Update& update);
  void OnSessionChanged();

  base::WeakPtr<TtcDebugToolsService> service_;
  mojo::Remote<ttc_debug::mojom::Page> page_;
  mojo::Receiver<ttc_debug::mojom::PageHandler> receiver_;
  base::CallbackListSubscription update_subscription_;
  base::CallbackListSubscription session_subscription_;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_DEBUG_TTC_DEBUG_PAGE_HANDLER_H_
