// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_DNS_ADDRESS_SORTER_ANDROID_H_
#define NET_DNS_ADDRESS_SORTER_ANDROID_H_

#include <vector>

#include "base/functional/callback.h"
#include "base/types/expected.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/net_errors.h"
#include "net/base/net_export.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/network_handle.h"
#include "net/dns/address_sorter.h"

namespace net {

// Android-specific implementation of AddressSorter that delegates address
// sorting to Android's dnsproxyd via net::android::SortAddresses.
//
// Only supported when `net::android::IsSortAddressesSupported()` is true
// (Cronet in AOSP); default-constructing this class otherwise will CHECK-fail.
class NET_EXPORT_PRIVATE AddressSorterAndroid : public AddressSorter {
 public:
  using SortAddressesCallback =
      base::RepeatingCallback<base::expected<std::vector<IPAddress>, Error>(
          handles::NetworkHandle,
          const std::vector<IPAddress>&)>;

  AddressSorterAndroid();
  // Allows overriding the underlying address-sorting function for testing.
  explicit AddressSorterAndroid(SortAddressesCallback sort_addresses_callback);
  AddressSorterAndroid(const AddressSorterAndroid&) = delete;
  AddressSorterAndroid& operator=(const AddressSorterAndroid&) = delete;
  ~AddressSorterAndroid() override;

  // AddressSorter:
  void Sort(const std::vector<IPEndPoint>& endpoints,
            const NetworkAnonymizationKey& anonymization_key,
            handles::NetworkHandle target_network,
            CallbackType callback) const override;

 private:
  SortAddressesCallback sort_addresses_callback_;
};

}  // namespace net

#endif  // NET_DNS_ADDRESS_SORTER_ANDROID_H_
