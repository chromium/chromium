// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/payments/update_payment_details_function.h"

#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_payment_details_update.h"
#include "third_party/blink/renderer/modules/payments/payment_request_delegate.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-primitive.h"

namespace blink {

UpdatePaymentDetailsResolve::UpdatePaymentDetailsResolve(
    PaymentRequestDelegate* delegate)
    : delegate_(delegate) {
  DCHECK(delegate_);
}

void UpdatePaymentDetailsResolve::Trace(Visitor* visitor) const {
  visitor->Trace(delegate_);
  ThenCallable<PaymentDetailsUpdate, UpdatePaymentDetailsResolve>::Trace(
      visitor);
}

void UpdatePaymentDetailsResolve::React(ScriptState* script_state,
                                        PaymentDetailsUpdate* value) {
  if (!delegate_) {
    return;
  }
  delegate_.Release()->OnUpdatePaymentDetails(script_state, value);
}

UpdatePaymentDetailsReject::UpdatePaymentDetailsReject(
    PaymentRequestDelegate* delegate)
    : delegate_(delegate) {
  DCHECK(delegate_);
}

void UpdatePaymentDetailsReject::Trace(Visitor* visitor) const {
  visitor->Trace(delegate_);
  ThenCallable<IDLAny, UpdatePaymentDetailsReject>::Trace(visitor);
}

void UpdatePaymentDetailsReject::React(ScriptState* script_state,
                                       ScriptValue value) {
  if (!delegate_) {
    return;
  }
  PaymentRequestDelegate* delegate = delegate_.Release();

  v8::Isolate* isolate = script_state->GetIsolate();
  if (isolate->IsExecutionTerminating()) {
    // Still notify the delegate to close Mojo (dismissing the payment UI) and
    // detach pending resolvers without entering V8; `error` is unused on the
    // terminating path.
    delegate->OnUpdatePaymentDetailsFailure(g_empty_string);
    return;
  }

  // `error` may cross JS worlds when updateWith() is called from a different
  // world than show()/retry(); passing a plain string rather than a V8 object
  // avoids cross-world wrapper leakage.
  String error = "Failed to update payment details.";
  if (script_state->ContextIsValid() && !value.IsEmpty()) {
    v8::TryCatch try_catch(isolate);
    v8::Local<v8::String> v8_string;
    if (value.V8Value()
            ->ToString(script_state->GetContext())
            .ToLocal(&v8_string)) {
      error = ToCoreString(isolate, v8_string);
    } else if (try_catch.HasTerminated() || isolate->IsExecutionTerminating()) {
      // If stringifying caused V8 execution to terminate, still notify the
      // delegate to close Mojo (dismissing the payment UI) and detach pending
      // resolvers without entering V8; `error` is unused.
      delegate->OnUpdatePaymentDetailsFailure(g_empty_string);
      return;
    } else {
      try_catch.Reset();
    }
  }
  delegate->OnUpdatePaymentDetailsFailure(error);
}

}  // namespace blink
