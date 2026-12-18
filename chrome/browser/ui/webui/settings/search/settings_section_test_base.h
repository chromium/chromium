// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SETTINGS_SECTION_TEST_BASE_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SETTINGS_SECTION_TEST_BASE_H_

#include <concepts>
#include <memory>
#include <optional>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "components/user_manager/user_manager.h"
#endif

namespace settings_search {

// Base test fixture for `SettingsSection` subclass unit tests.
//
// Owns the task environment, default profile, registry, and section instance
// (destroyed before `registry_` and `profile_`). Simple suites can alias
// directly:
//   using FooSectionTest = SettingsSectionTestBase<FooSection>;
template <typename Section>
class SettingsSectionTestBase : public testing::Test {
  static_assert(std::derived_from<Section, SettingsSection>);

 public:
  SettingsSectionTestBase() = default;
  SettingsSectionTestBase(const SettingsSectionTestBase&) = delete;
  SettingsSectionTestBase& operator=(const SettingsSectionTestBase&) = delete;
  ~SettingsSectionTestBase() override = default;

  void ResetSection() { section_.reset(); }

 protected:
  void RegisterItems() { RegisterItems(&profile_); }

  void RegisterItems(Profile* profile) {
    section_.reset();
    registry_.emplace();
    section_ = std::make_unique<Section>(&*registry_, profile);
  }

  std::vector<mojom::SettingId> GetIds() const {
    std::vector<mojom::SettingId> ids;
    for (const raw_ptr<SettingsSearchItem>& item : registry_->GetItems()) {
      ids.push_back(item->id());
    }
    return ids;
  }

  const SettingsSearchItem& GetItem(mojom::SettingId id) const {
    for (const raw_ptr<SettingsSearchItem>& item : registry_->GetItems()) {
      if (item->id() == id) {
        return *item;
      }
    }
    NOTREACHED();
  }

  TestingProfile& profile() { return profile_; }
  SettingsSearchRegistry& registry() { return *registry_; }
  const SettingsSearchRegistry& registry() const { return *registry_; }

#if BUILDFLAG(IS_CHROMEOS)
  ash::FakeChromeUserManager* user_manager() {
    return static_cast<ash::FakeChromeUserManager*>(
        user_manager::UserManager::Get());
  }
#endif

 private:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  std::optional<SettingsSearchRegistry> registry_{std::in_place};
  // Declared last so the section detaches from `registry_` and `profile_`
  // before they are destroyed.
  std::unique_ptr<Section> section_;
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SETTINGS_SECTION_TEST_BASE_H_
