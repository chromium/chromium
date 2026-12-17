// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_transport_test_helpers.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/bind.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/network/public/mojom/p2p.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/workers/worker_reporting_proxy.h"
#include "third_party/blink/renderer/core/workers/worker_thread_test_helper.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_transport_dependencies.h"
#include "third_party/blink/renderer/platform/scheduler/public/worker_pool.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

namespace {

class FakeP2PSocketManager : public network::mojom::blink::P2PSocketManager {
 public:
  static void Bind(mojo::ScopedMessagePipeHandle handle) {
    // The fake deletes itself when the other end of the pipe goes away. That
    // is done by the sequence that it is bound on, which therefore must not
    // be the calling one: the other end can outlive the thread of a worker.
    worker_pool::CreateSequencedTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](mojo::PendingReceiver<network::mojom::blink::P2PSocketManager>
                   receiver) {
              mojo::MakeSelfOwnedReceiver(
                  std::make_unique<FakeP2PSocketManager>(),
                  std::move(receiver));
            },
            mojo::PendingReceiver<network::mojom::blink::P2PSocketManager>(
                std::move(handle))));
  }

  // network::mojom::blink::P2PSocketManager:
  void StartNetworkNotifications(
      mojo::PendingRemote<network::mojom::blink::P2PNetworkNotificationClient>
          client) override {}
  void GetHostAddress(const String& host_name,
                      std::optional<net::AddressFamily> address_family,
                      bool enable_mdns,
                      GetHostAddressCallback callback) override {
    std::move(callback).Run({});
  }
  void CreateSocket(
      network::P2PSocketType type,
      const net::IPEndPoint& local_address,
      const network::P2PPortRange& port_range,
      const network::P2PHostAndIPEndPoint& remote_address,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      mojo::PendingRemote<network::mojom::blink::P2PSocketClient> client,
      mojo::PendingReceiver<network::mojom::blink::P2PSocket> socket) override {
  }
};

}  // namespace

void RunOnRtcTransportNetworkThread(base::FunctionRef<void()> task) {
  base::WaitableEvent done;
  RtcTransportDependencies::NetworkTaskRunner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&] {
        task();
        done.Signal();
      }));
  done.Wait();
}

void FlushRtcTransportNetworkThread() {
  RunOnRtcTransportNetworkThread([] {});
}

void InstallFakeP2PSocketManager(ExecutionContext& context) {
  context.GetBrowserInterfaceBroker().SetBinderForTesting(
      network::mojom::blink::P2PSocketManager::Name_,
      base::BindRepeating(&FakeP2PSocketManager::Bind));
}

ScopedBlockedRtcTransportNetworkThread::
    ScopedBlockedRtcTransportNetworkThread() {
  base::WaitableEvent blocked;
  RtcTransportDependencies::NetworkTaskRunner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&blocked, this] {
        blocked.Signal();
        unblock_.Wait();
      }));
  blocked.Wait();
}

ScopedBlockedRtcTransportNetworkThread::
    ~ScopedBlockedRtcTransportNetworkThread() {
  UnblockAndFlush();
}

void ScopedBlockedRtcTransportNetworkThread::UnblockAndFlush() {
  if (!blocked_) {
    return;
  }
  blocked_ = false;
  unblock_.Signal();
  // Besides running the queued tasks, this makes sure that the blocking task
  // is no longer using `unblock_`.
  FlushRtcTransportNetworkThread();
}

class RtcTransportTestWorker::ReportingProxy final
    : public WorkerReportingProxy {
 public:
  void WaitUntilDidEvaluateTopLevelScript() {
    did_evaluate_top_level_script_.Wait();
  }

  // WorkerReportingProxy:
  void DidEvaluateTopLevelScript(
      bool success,
      const JavaScriptFrameworkDetectionResult& result) override {
    did_evaluate_top_level_script_.Signal();
  }

 private:
  base::WaitableEvent did_evaluate_top_level_script_;
};

RtcTransportTestWorker::RtcTransportTestWorker()
    : reporting_proxy_(std::make_unique<ReportingProxy>()),
      worker_thread_(std::make_unique<WorkerThreadForTest>(*reporting_proxy_)) {
  const KURL url("https://example.com/worker.js");
  scoped_refptr<SecurityOrigin> origin = SecurityOrigin::Create(url);
  worker_thread_->StartWithSourceCode(origin.get(), "/* empty */", url);
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();
  RunOnWorkerThread(
      [](ExecutionContext& context) { InstallFakeP2PSocketManager(context); });
}

RtcTransportTestWorker::~RtcTransportTestWorker() {
  TerminateAndWait();
}

void RtcTransportTestWorker::RunOnWorkerThread(
    base::FunctionRef<void(ExecutionContext&)> task) {
  CHECK(!terminated_);
  base::WaitableEvent done;
  worker_thread_->GetWorkerBackingThread()
      .BackingThread()
      .GetTaskRunner()
      ->PostTask(FROM_HERE, base::BindLambdaForTesting([&] {
                   task(*worker_thread_->GlobalScope());
                   done.Signal();
                 }));
  done.Wait();
}

void RtcTransportTestWorker::TerminateAndWait() {
  if (terminated_) {
    return;
  }
  terminated_ = true;
  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
}

}  // namespace blink
