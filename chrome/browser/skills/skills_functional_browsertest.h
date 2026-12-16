// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SKILLS_SKILLS_FUNCTIONAL_BROWSERTEST_H_
#define CHROME_BROWSER_SKILLS_SKILLS_FUNCTIONAL_BROWSERTEST_H_

#include <string>
#include <string_view>

#include "base/test/gmock_expected_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "base/values.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/skills/skills_service_factory.h"
#include "components/skills/features.h"
#include "components/skills/public/skills_service.h"
#include "content/public/test/browser_test_utils.h"

namespace skills {

base::expected<glic::mojom::SkillPtr, std::string> ToMojoSkill(
    const base::Value& value);

// Mixin for Chrome Skills functional tests.
// Provides shared helpers for interacting with the Skills-related endpoints of
// the Glic API, with support for Mojo struct validation.
// NOTE: This class focuses on wrapping API endpoints that take in arguments and
// do not return observable data.
// To validate those, modify and listen on changes to the Skills section of the
// test client.
template <typename T>
class SkillsFunctionalBrowserTestMixin : public T {
 public:
  SkillsFunctionalBrowserTestMixin() {
    this->SetGlicPagePath("/glic/test_client/index.html");
    scoped_feature_list_.InitWithFeatures({features::kSkillsEnabled},
                                          {features::kSkillsWebViewV2Enabled});
  }
  ~SkillsFunctionalBrowserTestMixin() override = default;

 protected:
  void SetUpOnMainThread() override {
    T::SetUpOnMainThread();
    GetSkillsService()->SetServiceStatusForTesting(
        skills::SkillsService::ServiceStatus::kReady);
  }

  skills::SkillsService* GetSkillsService() {
    return skills::SkillsServiceFactory::GetForProfile(this->GetProfile());
  }

  base::expected<base::Value, std::string> EvalJsInGlic(
      std::string_view script) {
    glic::GlicInstanceImpl* instance = nullptr;
    if (auto* active = this->coordinator().GetActiveInstance()) {
      instance = static_cast<glic::GlicInstanceImpl*>(active);
    } else if (auto* tab = this->GetTabListInterface()->GetActiveTab()) {
      instance = this->GetInstanceForTab(tab);
    }
    if (!instance) {
      instance = this->GetOnlyGlicInstance();
    }
    if (!instance || !instance->host().GetGuestMainFrame()) {
      return base::unexpected("Glic guest main frame is not available.");
    }
    content::EvalJsResult result =
        content::EvalJs(instance->host().GetGuestMainFrame(), script);
    if (!result.is_ok()) {
      return base::unexpected(result.ExtractError());
    }
    return base::ok(std::move(result).TakeValue());
  }

  // Helper to call createSkill via the TS API (triggers UI).
  void CreateSkill(const glic::mojom::CreateSkillRequestPtr& request) {
    base::DictValue dict;
    if (!request->id.empty()) {
      dict.Set("id", request->id);
    }
    if (!request->name.empty()) {
      dict.Set("name", request->name);
    }
    if (!request->icon.empty()) {
      dict.Set("icon", request->icon);
    }
    if (!request->prompt.empty()) {
      dict.Set("prompt", request->prompt);
    }
    if (!request->description.empty()) {
      dict.Set("description", request->description);
    }
    dict.Set("source", static_cast<int>(request->source));

    EXPECT_OK(EvalJsInGlic(content::JsReplace(
        "window.client.browser.createSkill($1)", std::move(dict))));
  }

  // Helper to call updateSkill via the TS API (triggers UI).
  void UpdateSkill(const glic::mojom::UpdateSkillRequestPtr& request) {
    base::DictValue dict;
    CHECK(!request->id.empty());
    dict.Set("id", request->id);

    EXPECT_OK(EvalJsInGlic(content::JsReplace(
        "window.client.browser.updateSkill($1)", std::move(dict))));
  }

  // Helper to call getSkill via the TS API and return a Mojo struct.
  base::expected<glic::mojom::SkillPtr, std::string> GetSkill(
      const std::string& skill_id) {
    ASSIGN_OR_RETURN(base::Value result,
                     EvalJsInGlic(content::JsReplace(
                         "window.client.browser.getSkill($1)", skill_id)));
    return ToMojoSkill(result);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

using SkillsFunctionalBrowserTestBase =
    SkillsFunctionalBrowserTestMixin<glic::GlicBrowserTest>;

}  // namespace skills

#endif  // CHROME_BROWSER_SKILLS_SKILLS_FUNCTIONAL_BROWSERTEST_H_
