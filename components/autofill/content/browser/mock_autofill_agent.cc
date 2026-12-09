// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/content/browser/mock_autofill_agent.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/test/gmock_callback_support.h"
#include "content/public/browser/render_frame_host.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"

namespace autofill {

MockAutofillAgent::MockAutofillAgent() {
  ON_CALL(*this, TriggerFormExtractionWithResponse)
      .WillByDefault(base::test::RunOnceCallbackRepeatedly<1>(true));
}

MockAutofillAgent::~MockAutofillAgent() = default;

void MockAutofillAgent::BindForTesting(content::RenderFrameHost& rfh) {
  rfh.GetRemoteAssociatedInterfaces()->OverrideBinderForTesting(
      mojom::AutofillAgent::Name_,
      base::BindRepeating(&MockAutofillAgent::BindPendingReceiver,
                          weak_ptr_factory_.GetWeakPtr()));
}

void MockAutofillAgent::BindPendingReceiver(
    mojo::ScopedInterfaceEndpointHandle handle) {
  receivers_.Add(this, mojo::PendingAssociatedReceiver<mojom::AutofillAgent>(
                           std::move(handle)));
}

}  // namespace autofill
