// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_COMPUTE_PRESSURE_PRESSURE_OBSERVER_TEST_UTILS_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_COMPUTE_PRESSURE_PRESSURE_OBSERVER_TEST_UTILS_H_

#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "services/device/public/mojom/pressure_manager.mojom-blink.h"
#include "services/device/public/mojom/pressure_update.mojom-blink-forward.h"
#include "third_party/blink/public/mojom/compute_pressure/web_pressure_manager.mojom-blink.h"
#include "third_party/blink/public/mojom/compute_pressure/web_pressure_update.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/deque.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"

namespace blink {

class ExceptionState;
class LocalDOMWindow;
class LocalFrame;
class ScriptState;

class FakePressureService final : public mojom::blink::WebPressureManager {
 public:
  FakePressureService();
  ~FakePressureService() override;

  void BindRequest(mojo::ScopedMessagePipeHandle handle);

  void SendUpdate(mojom::blink::WebPressureUpdatePtr update);

  // mojom::blink::WebPressureManager implementation.
  void AddClient(
      device::mojom::blink::PressureSource source,
      mojo::PendingAssociatedRemote<mojom::blink::WebPressureClient> client,
      AddClientCallback callback) override;

  void SetShouldDeferAddClient(bool should_defer);
  void RespondToNextAddClient(
      device::mojom::blink::PressureManagerAddClientResult result);
  bool HasPendingAddClientCallbacks() const;
  wtf_size_t PendingAddClientCallbackCount() const;
  void DisconnectClientRemote();

  void Reset();

 private:
  void OnConnectionError();

  bool should_defer_add_client_ = false;
  Deque<AddClientCallback> pending_add_client_callbacks_;
  mojo::AssociatedRemote<mojom::blink::WebPressureClient> client_remote_;
  mojo::Receiver<mojom::blink::WebPressureManager> manager_receiver_{this};
};

class ComputePressureTestingContext final {
  STACK_ALLOCATED();

 public:
  explicit ComputePressureTestingContext(
      FakePressureService* mock_pressure_service);
  ComputePressureTestingContext(FakePressureService* mock_pressure_service,
                                const KURL& url);

  ~ComputePressureTestingContext();

  LocalDOMWindow* DomWindow();
  LocalFrame& GetFrame();
  ScriptState* GetScriptState();
  v8::Isolate* GetIsolate();
  ExceptionState& GetExceptionState();
  void PerformMicrotaskCheckpoint();

 private:
  V8TestingScope testing_scope_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_COMPUTE_PRESSURE_PRESSURE_OBSERVER_TEST_UTILS_H_
