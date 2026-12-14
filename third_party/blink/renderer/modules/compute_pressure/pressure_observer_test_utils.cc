// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/compute_pressure/pressure_observer_test_utils.h"

#include <utility>

#include "base/check.h"
#include "base/run_loop.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "services/device/public/mojom/pressure_update.mojom-blink.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/compute_pressure/web_pressure_update.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"

namespace blink {

FakePressureService::FakePressureService() = default;
FakePressureService::~FakePressureService() {
  Reset();
}

void FakePressureService::BindRequest(mojo::ScopedMessagePipeHandle handle) {
  mojo::PendingReceiver<mojom::blink::WebPressureManager> receiver(
      std::move(handle));
  DCHECK(!manager_receiver_.is_bound());
  manager_receiver_.Bind(std::move(receiver));
  manager_receiver_.set_disconnect_handler(
      BindOnce(&FakePressureService::OnConnectionError, Unretained(this)));
}

void FakePressureService::SendUpdate(
    mojom::blink::WebPressureUpdatePtr update) {
  client_remote_->OnPressureUpdated(std::move(update));
}

void FakePressureService::AddClient(
    device::mojom::blink::PressureSource source,
    mojo::PendingAssociatedRemote<mojom::blink::WebPressureClient> client,
    AddClientCallback callback) {
  // Reset any prior remote to support re-observing after unobserve().
  client_remote_.reset();
  client_remote_.Bind(std::move(client));

  if (should_defer_add_client_) {
    pending_add_client_callbacks_.push_back(std::move(callback));
    return;
  }

  std::move(callback).Run(
      device::mojom::blink::PressureManagerAddClientResult::kOk);
}

void FakePressureService::SetShouldDeferAddClient(bool should_defer) {
  should_defer_add_client_ = should_defer;
}

void FakePressureService::RespondToNextAddClient(
    device::mojom::blink::PressureManagerAddClientResult result) {
  ASSERT_FALSE(pending_add_client_callbacks_.empty());
  AddClientCallback callback = pending_add_client_callbacks_.TakeFirst();
  std::move(callback).Run(result);
}

bool FakePressureService::HasPendingAddClientCallbacks() const {
  return !pending_add_client_callbacks_.empty();
}

wtf_size_t FakePressureService::PendingAddClientCallbackCount() const {
  return pending_add_client_callbacks_.size();
}

void FakePressureService::DisconnectClientRemote() {
  client_remote_.reset();
}

void FakePressureService::Reset() {
  manager_receiver_.reset();
  client_remote_.reset();
  pending_add_client_callbacks_.clear();
}

void FakePressureService::OnConnectionError() {
  Reset();
}

ComputePressureTestingContext::ComputePressureTestingContext(
    FakePressureService* mock_pressure_service)
    : ComputePressureTestingContext(mock_pressure_service, KURL()) {}

ComputePressureTestingContext::ComputePressureTestingContext(
    FakePressureService* mock_pressure_service,
    const KURL& url)
    : testing_scope_(url) {
  DomWindow()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::WebPressureManager::Name_,
      BindRepeating(&FakePressureService::BindRequest,
                    Unretained(mock_pressure_service)));
}

ComputePressureTestingContext::~ComputePressureTestingContext() {
  // Remove the testing binder to avoid crashes between tests caused by
  // our mocks rebinding an already-bound Binding.
  // See https://crbug.com/1010116 for more information.
  DomWindow()->GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::WebPressureManager::Name_, {});
}

LocalDOMWindow* ComputePressureTestingContext::DomWindow() {
  return testing_scope_.GetFrame().DomWindow();
}

LocalFrame& ComputePressureTestingContext::GetFrame() {
  return testing_scope_.GetFrame();
}

ScriptState* ComputePressureTestingContext::GetScriptState() {
  return testing_scope_.GetScriptState();
}

v8::Isolate* ComputePressureTestingContext::GetIsolate() {
  return testing_scope_.GetIsolate();
}

ExceptionState& ComputePressureTestingContext::GetExceptionState() {
  return testing_scope_.GetExceptionState();
}

void ComputePressureTestingContext::PerformMicrotaskCheckpoint() {
  testing_scope_.PerformMicrotaskCheckpoint();
}

}  // namespace blink
