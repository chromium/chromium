// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/hid/hid_policy_allowed_devices.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/values.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "services/device/public/mojom/hid.mojom.h"
#include "url/gurl.h"

namespace {

constexpr char kPrefDevicesKey[] = "devices";
constexpr char kPrefProductIdKey[] = "product_id";
constexpr char kPrefUrlsKey[] = "urls";
constexpr char kPrefUsageKey[] = "usage";
constexpr char kPrefUsagePageKey[] = "usage_page";
constexpr char kPrefUsagesKey[] = "usages";
constexpr char kPrefVendorIdKey[] = "vendor_id";

}  // namespace

HidPolicyAllowedDevices::HidPolicyAllowedDevices(PrefService* pref_service,
                                                 bool on_login_screen)
    : allow_devices_for_urls_pref_name_(
          on_login_screen
              ? prefs::kManagedWebHidAllowDevicesForUrlsOnLoginScreen
              : prefs::kManagedWebHidAllowDevicesForUrls) {
  pref_change_registrar_.Init(pref_service);
  // The lifetime of |pref_change_registrar_| is managed by this class so it is
  // safe to use base::Unretained here.
  pref_change_registrar_.Add(
      prefs::kManagedWebHidAllowAllDevicesForUrls,
      base::BindRepeating(
          &HidPolicyAllowedDevices::LoadAllowAllDevicesForUrlsPolicy,
          base::Unretained(this)));
  pref_change_registrar_.Add(
      allow_devices_for_urls_pref_name_,
      base::BindRepeating(
          &HidPolicyAllowedDevices::LoadAllowDevicesForUrlsPolicy,
          base::Unretained(this)));
  pref_change_registrar_.Add(
      prefs::kManagedWebHidAllowDevicesWithHidUsagesForUrls,
      base::BindRepeating(
          &HidPolicyAllowedDevices::LoadAllowDevicesWithHidUsagesForUrlsPolicy,
          base::Unretained(this)));

  LoadAllowAllDevicesForUrlsPolicy();
  LoadAllowDevicesForUrlsPolicy();
  LoadAllowDevicesWithHidUsagesForUrlsPolicy();
}

HidPolicyAllowedDevices::~HidPolicyAllowedDevices() = default;

// static
void HidPolicyAllowedDevices::RegisterLocalStatePrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterListPref(prefs::kManagedWebHidAllowAllDevicesForUrls);
  registry->RegisterListPref(prefs::kManagedWebHidAllowDevicesForUrls);
  registry->RegisterListPref(
      prefs::kManagedWebHidAllowDevicesForUrlsOnLoginScreen);
  registry->RegisterListPref(
      prefs::kManagedWebHidAllowDevicesWithHidUsagesForUrls);
}

bool HidPolicyAllowedDevices::HasDevicePermission(
    const url::Origin& origin,
    const device::mojom::HidDeviceInfo& device) {
  if (all_devices_policy_.contains(origin)) {
    return true;
  }

  auto vendor_it = vendor_policy_.find(device.vendor_id);
  if (vendor_it != vendor_policy_.end() && vendor_it->second.contains(origin)) {
    return true;
  }

  auto device_it = device_policy_.find({device.vendor_id, device.product_id});
  if (device_it != device_policy_.end() && device_it->second.contains(origin)) {
    return true;
  }

  for (const auto& collection : device.collections) {
    auto usage_page_it = usage_page_policy_.find(collection->usage->usage_page);
    if (usage_page_it != usage_page_policy_.end() &&
        usage_page_it->second.contains(origin)) {
      return true;
    }

    auto usage_it = usage_policy_.find(
        {collection->usage->usage_page, collection->usage->usage});
    if (usage_it != usage_policy_.end() && usage_it->second.contains(origin)) {
      return true;
    }
  }

  return false;
}

void HidPolicyAllowedDevices::LoadAllowAllDevicesForUrlsPolicy() {
  all_devices_policy_.clear();

  const base::ListValue& pref_value = pref_change_registrar_.prefs()->GetList(
      prefs::kManagedWebHidAllowAllDevicesForUrls);

  // The pref value has already been validated by the policy handler, so it is
  // safe to assume that |pref_value| follows the policy template.
  for (const auto& url_value : pref_value) {
    url::Origin origin = url::Origin::Create(GURL(url_value.GetString()));
    if (!origin.opaque()) {
      all_devices_policy_.insert(std::move(origin));
    }
  }
}

void HidPolicyAllowedDevices::LoadAllowDevicesForUrlsPolicy() {
  device_policy_.clear();
  vendor_policy_.clear();

  const auto& pref_value = pref_change_registrar_.prefs()->GetList(
      allow_devices_for_urls_pref_name_);

  // The pref value has already been validated by the policy handler, so it is
  // safe to assume that |pref_value| follows the policy template.
  for (const auto& item : pref_value) {
    const base::ListValue* urls_value = item.GetDict().FindList(kPrefUrlsKey);
    CHECK(urls_value, base::NotFatalUntil::M161);

    std::vector<url::Origin> urls;
    for (const auto& url_value : *urls_value) {
      url::Origin origin = url::Origin::Create(GURL(url_value.GetString()));
      if (!origin.opaque()) {
        urls.push_back(std::move(origin));
      }
    }

    if (urls.empty())
      continue;

    const base::ListValue* devices_value =
        item.GetDict().FindList(kPrefDevicesKey);
    CHECK(devices_value, base::NotFatalUntil::M161);
    for (const auto& device_value : *devices_value) {
      const std::optional<int> vendor_id_value =
          device_value.GetDict().FindInt(kPrefVendorIdKey);
      CHECK(vendor_id_value, base::NotFatalUntil::M161);

      const std::optional<int> product_id_value =
          device_value.GetDict().FindInt(kPrefProductIdKey);
      // "product_id" is optional. If it is not specified, the policy matches
      // any device with the given vendor ID.
      if (product_id_value) {
        device_policy_[{*vendor_id_value, *product_id_value}].insert(
            urls.begin(), urls.end());
      } else {
        vendor_policy_[*vendor_id_value].insert(urls.begin(), urls.end());
      }
    }
  }
}

void HidPolicyAllowedDevices::LoadAllowDevicesWithHidUsagesForUrlsPolicy() {
  usage_policy_.clear();
  usage_page_policy_.clear();

  const base::ListValue& pref_value = pref_change_registrar_.prefs()->GetList(
      prefs::kManagedWebHidAllowDevicesWithHidUsagesForUrls);

  // The pref value has already been validated by the policy handler, so it is
  // safe to assume that |pref_value| follows the policy template.
  for (const auto& item : pref_value) {
    const base::ListValue* urls_value = item.GetDict().FindList(kPrefUrlsKey);
    CHECK(urls_value, base::NotFatalUntil::M161);

    std::vector<url::Origin> urls;
    for (const auto& url_value : *urls_value) {
      url::Origin origin = url::Origin::Create(GURL(url_value.GetString()));
      if (!origin.opaque()) {
        urls.push_back(std::move(origin));
      }
    }

    if (urls.empty())
      continue;

    const base::ListValue* usages_value =
        item.GetDict().FindList(kPrefUsagesKey);
    CHECK(usages_value, base::NotFatalUntil::M161);
    for (const auto& usage_and_page_value : *usages_value) {
      const std::optional<int> usage_page_value =
          usage_and_page_value.GetDict().FindInt(kPrefUsagePageKey);
      CHECK(usage_page_value, base::NotFatalUntil::M161);

      const std::optional<int> usage_value =
          usage_and_page_value.GetDict().FindInt(kPrefUsageKey);
      // "usage" is optional. If "usage" is not specified, the policy matches
      // any device containing a top-level collection with the given usage page.
      if (usage_value) {
        usage_policy_[{*usage_page_value, *usage_value}].insert(urls.begin(),
                                                                urls.end());
      } else {
        usage_page_policy_[*usage_page_value].insert(urls.begin(), urls.end());
      }
    }
  }
}
