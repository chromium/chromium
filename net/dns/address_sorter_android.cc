// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/dns/address_sorter_android.h"

#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/metrics/histogram_functions.h"
#include "base/types/expected.h"
#include "net/android/network_library.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/net_errors.h"

namespace net {

AddressSorterAndroid::AddressSorterAndroid()
    : AddressSorterAndroid(base::BindRepeating(&android::SortAddresses)) {
  CHECK(android::IsSortAddressesSupported())
      << "AddressSorterAndroid is only supported in Cronet for AOSP builds.";
}

AddressSorterAndroid::AddressSorterAndroid(
    SortAddressesCallback sort_addresses_callback)
    : sort_addresses_callback_(std::move(sort_addresses_callback)) {
  CHECK(sort_addresses_callback_);
}

AddressSorterAndroid::~AddressSorterAndroid() = default;

void AddressSorterAndroid::Sort(
    const std::vector<IPEndPoint>& endpoints,
    const NetworkAnonymizationKey& anonymization_key,
    handles::NetworkHandle target_network,
    CallbackType callback) const {
  if (endpoints.size() <= 1) {
    std::move(callback).Run(true, endpoints);
    return;
  }

  std::vector<IPAddress> input_addresses =
      base::ToVector(endpoints, &IPEndPoint::address);

  base::expected<std::vector<IPAddress>, Error> sorted_addresses =
      sort_addresses_callback_.Run(target_network, input_addresses);
  if (!sorted_addresses.has_value()) {
    base::UmaHistogramSparse("Net.DNS.AddressSorterAndroid.Result",
                             -sorted_addresses.error());
    std::move(callback).Run(true, endpoints);
    return;
  }

  base::UmaHistogramSparse("Net.DNS.AddressSorterAndroid.Result", OK);
  std::move(callback).Run(
      true, base::ToVector(*sorted_addresses, [](const IPAddress& addr) {
        return IPEndPoint(addr, /*port=*/0);
      }));
}

}  // namespace net
