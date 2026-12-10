// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/public/tools/fuzzers/fuzz_impl.h"

#include <stdint.h>

#include <string>
#include <tuple>
#include <utility>

#include "base/types/expected.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/unverified.h"
#include "mojo/public/tools/fuzzers/fuzz.mojom.h"

FuzzImpl::FuzzImpl(mojo::PendingReceiver<fuzz::mojom::FuzzInterface> receiver)
    : receiver_(this, std::move(receiver)) {}

FuzzImpl::~FuzzImpl() {}

void FuzzImpl::FuzzBasic() {}

void FuzzImpl::FuzzBasicResp(FuzzBasicRespCallback callback) {
  std::move(callback).Run();
}

void FuzzImpl::FuzzBasicSyncResp(FuzzBasicSyncRespCallback callback) {
  std::move(callback).Run();
}

void FuzzImpl::FuzzArgs(fuzz::mojom::FuzzStructPtr a,
                        fuzz::mojom::FuzzStructPtr b) {}

void FuzzImpl::FuzzArgsResp(fuzz::mojom::FuzzStructPtr a,
                            fuzz::mojom::FuzzStructPtr b,
                            FuzzArgsRespCallback callback) {
  std::move(callback).Run();
}

void FuzzImpl::FuzzArgsSyncResp(fuzz::mojom::FuzzStructPtr a,
                                fuzz::mojom::FuzzStructPtr b,
                                FuzzArgsSyncRespCallback callback) {
  std::move(callback).Run();
}

void FuzzImpl::FuzzNullableValueArrays(
    fuzz::mojom::FuzzNullableValueArrayStructPtr s) {}

void FuzzImpl::FuzzAssociated(
    mojo::PendingAssociatedReceiver<fuzz::mojom::FuzzDummyInterface> receiver) {
  associated_receivers_.Add(this, std::move(receiver));
}

void FuzzImpl::FuzzUnverified(mojo::Unverified<int32_t> a,
                              mojo::Unverified<std::string> b,
                              mojo::Unverified<fuzz::mojom::FuzzStructPtr> c) {
  // Omit mojo::ReportBadMessage(): fuzzer harnesses dispatch directly via
  // Router::SimulateReceivingMessageForTesting() without a bad-message handler.
  auto check = [](bool ok) -> base::expected<void, std::string> {
    return ok ? base::expected<void, std::string>()
              : base::unexpected("invalid");
  };
  base::expected<int32_t, std::string> validated_a =
      std::move(a).Extract([&](const int32_t& v) { return check(v >= 0); });
  if (!validated_a.has_value()) {
    return;
  }
  if (!std::move(c)
           .Extract([&](const fuzz::mojom::FuzzStructPtr&) {
             return check(*validated_a % 2 == 0);
           })
           .has_value()) {
    return;
  }
  std::ignore =
      std::move(b).Extract([](const std::string&) { return base::ok(); });
}

void FuzzImpl::Ping() {}
