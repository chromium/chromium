// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/webui_toolbar/initial_webui_features_switch.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "base/base_switches.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/string_util.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/common/chrome_switches.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace webui_toolbar {

namespace {

std::string ExpectedEnabledOverride(const InitialWebUIFeature& feature) {
  std::string out(feature.name);
  if (!feature.params.empty()) {
    out += "<Study";
    out += feature.name;
  }
  return out;
}

size_t CountParsedEnableFeature(const base::CommandLine& cl,
                                std::string_view target_name) {
  size_t count = 0;
  for (std::string_view entry : base::FeatureList::SplitFeatureListString(
           cl.GetSwitchValueASCII(switches::kEnableFeatures))) {
    std::string name, study, group, params;
    if (base::FeatureList::ParseEnableFeatureString(entry, &name, &study,
                                                    &group, &params)) {
      std::string_view normalized = name;
      if (normalized.starts_with('*')) {
        normalized.remove_prefix(1);
      }
      if (normalized == target_name) {
        ++count;
      }
    }
  }
  return count;
}

class InitialWebUIFeaturesSwitchTest : public ::testing::Test {
 protected:
  void InitFeatureList(const base::CommandLine& cl,
                       std::set<std::string>* enabled_overrides,
                       std::set<std::string>* disabled_overrides) {
    scoped_null_.InitWithNullFeatureAndFieldTrialLists();
    field_trial_list_ = std::make_unique<base::FieldTrialList>();
    base::FieldTrialList::CreateFieldTrial("TestStudy", "TestGroup");
    auto feature_list = std::make_unique<base::FeatureList>();
    feature_list->InitFromCommandLine(
        cl.GetSwitchValueASCII(switches::kEnableFeatures),
        cl.GetSwitchValueASCII(switches::kDisableFeatures));
    scoped_active_.InitWithFeatureList(std::move(feature_list));

    std::string enabled_str, disabled_str;
    base::FeatureList::GetInstance()->GetFeatureOverrides(&enabled_str,
                                                          &disabled_str);
    auto to_set = [](std::string_view csv) {
      std::set<std::string> out;
      for (std::string_view item :
           base::FeatureList::SplitFeatureListString(csv)) {
        out.emplace(item);
      }
      return out;
    };
    *enabled_overrides = to_set(enabled_str);
    *disabled_overrides = to_set(disabled_str);
  }

 private:
  base::test::ScopedFeatureList scoped_null_;
  std::unique_ptr<base::FieldTrialList> field_trial_list_;
  base::test::ScopedFeatureList scoped_active_;
};

TEST_F(InitialWebUIFeaturesSwitchTest, Enabled) {
  base::CommandLine cl(base::CommandLine::NO_PROGRAM);
  cl.AppendSwitchASCII(switches::kInitialWebUIFeatures, "enabled");
  cl.AppendSwitchASCII(switches::kEnableFeatures,
                       "CustomFeature,"
                       "InitialWebUISurfaceSync:deadline_in_frames/1,"
                       "TopChromeWebUISharedRenderer.MyGroup");
  cl.AppendSwitchASCII(switches::kDisableFeatures,
                       "InitialWebUI<TestStudy,*WebUIHomeButton");

  ExpandInitialWebUIFeaturesSwitch(cl);

  EXPECT_EQ(CountParsedEnableFeature(cl, "InitialWebUISurfaceSync"), 1u);
  EXPECT_EQ(CountParsedEnableFeature(cl, "TopChromeWebUISharedRenderer"), 1u);
  EXPECT_EQ(CountParsedEnableFeature(cl, "WebUIReloadButton"), 1u);

  std::set<std::string> enabled, disabled;
  InitFeatureList(cl, &enabled, &disabled);
  EXPECT_TRUE(enabled.contains("CustomFeature"));
  EXPECT_TRUE(
      enabled.contains("InitialWebUISurfaceSync<StudyInitialWebUISurfaceSync"));
  EXPECT_EQ(base::GetFieldTrialParamValue("StudyInitialWebUISurfaceSync",
                                          "deadline_in_frames"),
            "1");
  EXPECT_TRUE(enabled.contains("TopChromeWebUISharedRenderer"));
  EXPECT_TRUE(enabled.contains("WebUIReloadButton<StudyWebUIReloadButton"));
  EXPECT_EQ(base::GetFieldTrialParamValue("StudyWebUIReloadButton",
                                          "WebUIReloadButtonPrewarmWebUI"),
            "true");
  EXPECT_TRUE(enabled.contains("*WebUIHomeButton"));
  EXPECT_TRUE(disabled.contains("InitialWebUI<TestStudy"));
  ASSERT_FALSE(kStartupOptimizationFeatures.empty());
  EXPECT_TRUE(enabled.contains(
      ExpectedEnabledOverride(kStartupOptimizationFeatures[0])));
  EXPECT_FALSE(enabled.contains("WebUIToolbar"));
  EXPECT_FALSE(disabled.contains("WebUIToolbar"));

  // Re-running expansion is idempotent.
  const std::string already_expanded =
      cl.GetSwitchValueASCII(switches::kEnableFeatures);
  ExpandInitialWebUIFeaturesSwitch(cl);
  EXPECT_EQ(cl.GetSwitchValueASCII(switches::kEnableFeatures),
            already_expanded);
}

TEST_F(InitialWebUIFeaturesSwitchTest, Disabled) {
  base::CommandLine cl(base::CommandLine::NO_PROGRAM);
  cl.AppendSwitchASCII(switches::kInitialWebUIFeatures, "disabled");
  cl.AppendSwitchASCII(switches::kDisableFeatures, "ExistingDisabled");
  cl.AppendSwitchASCII(
      switches::kEnableFeatures,
      "InitialWebUI,*WebUIReloadButton,TopChromeWebUISharedRenderer.MyGroup");

  ExpandInitialWebUIFeaturesSwitch(cl);
  EXPECT_EQ(cl.GetSwitchValueASCII(switches::kDisableFeatures).find(':'),
            std::string::npos);

  std::set<std::string> enabled, disabled;
  InitFeatureList(cl, &enabled, &disabled);
  EXPECT_TRUE(disabled.contains("ExistingDisabled"));
  EXPECT_TRUE(disabled.contains("WebUILocationBar"));
  EXPECT_TRUE(disabled.contains("WebUIHomeButton"));
  EXPECT_TRUE(disabled.contains("WebUIToolbar"));
  ASSERT_FALSE(kStartupOptimizationFeatures.empty());
  EXPECT_TRUE(
      disabled.contains(std::string(kStartupOptimizationFeatures[0].name)));
  EXPECT_TRUE(enabled.contains("InitialWebUI"));
  EXPECT_TRUE(enabled.contains("*WebUIReloadButton"));
  EXPECT_TRUE(enabled.contains("TopChromeWebUISharedRenderer"));
  EXPECT_FALSE(disabled.contains("InitialWebUI"));
  EXPECT_FALSE(disabled.contains("WebUIReloadButton"));
  EXPECT_FALSE(disabled.contains("TopChromeWebUISharedRenderer"));

  // Creating --disable-features from scratch produces clean comma formatting.
  base::CommandLine fresh_cl(base::CommandLine::NO_PROGRAM);
  fresh_cl.AppendSwitchASCII(switches::kInitialWebUIFeatures, "disabled");
  ExpandInitialWebUIFeaturesSwitch(fresh_cl);
  const std::string fresh_disabled =
      fresh_cl.GetSwitchValueASCII(switches::kDisableFeatures);
  EXPECT_FALSE(fresh_disabled.empty());
  EXPECT_FALSE(fresh_disabled.starts_with(','));
  EXPECT_EQ(fresh_disabled.find(",,"), std::string::npos);
}

TEST_F(InitialWebUIFeaturesSwitchTest, StartupOptimizations) {
  ASSERT_GE(kStartupOptimizationFeatures.size(), 3u);
  const std::string already_enabled(kStartupOptimizationFeatures[0].name);
  const std::string explicit_disabled(kStartupOptimizationFeatures[1].name);
  const std::string expanded =
      ExpectedEnabledOverride(kStartupOptimizationFeatures[2]);

  base::CommandLine cl(base::CommandLine::NO_PROGRAM);
  cl.AppendSwitchASCII(switches::kInitialWebUIFeatures,
                       "startup-optimizations");
  cl.AppendSwitchASCII(
      switches::kEnableFeatures,
      "CustomFeature," + already_enabled + ",WebUIReloadButton");
  cl.AppendSwitchASCII(switches::kDisableFeatures, explicit_disabled);

  ExpandInitialWebUIFeaturesSwitch(cl);

  std::set<std::string> enabled, disabled;
  InitFeatureList(cl, &enabled, &disabled);
  EXPECT_EQ(CountParsedEnableFeature(cl, already_enabled), 1u);
  EXPECT_EQ(CountParsedEnableFeature(cl, explicit_disabled), 0u);
  EXPECT_TRUE(enabled.contains("CustomFeature"));
  EXPECT_TRUE(enabled.contains(already_enabled));
  EXPECT_TRUE(enabled.contains(expanded));
  EXPECT_TRUE(enabled.contains("WebUIReloadButton"));
  EXPECT_FALSE(disabled.contains("WebUIReloadButton"));
  EXPECT_FALSE(enabled.contains(explicit_disabled));
  EXPECT_TRUE(disabled.contains(explicit_disabled));
  EXPECT_FALSE(enabled.contains("InitialWebUI"));
  EXPECT_FALSE(enabled.contains("WebUIToolbar"));
  EXPECT_FALSE(enabled.contains("WebUIHomeButton"));
  EXPECT_TRUE(disabled.contains("WebUIHomeButton"));
  EXPECT_TRUE(disabled.contains("InitialWebUI"));
  EXPECT_TRUE(disabled.contains("WebUILocationBar"));
  EXPECT_TRUE(disabled.contains("WebUIToolbar"));

  base::CommandLine fresh_cl(base::CommandLine::NO_PROGRAM);
  fresh_cl.AppendSwitchASCII(switches::kInitialWebUIFeatures,
                             "startup-optimizations");
  ExpandInitialWebUIFeaturesSwitch(fresh_cl);
  EXPECT_EQ(fresh_cl.GetSwitchValueASCII(switches::kEnableFeatures),
            kStartupOptimizationEnableFeatures);
  EXPECT_EQ(fresh_cl.GetSwitchValueASCII(switches::kDisableFeatures),
            kInitialWebUISpecificDisableFeatures);

  // Re-running expansion is idempotent on both enable and disable switches.
  ExpandInitialWebUIFeaturesSwitch(fresh_cl);
  EXPECT_EQ(fresh_cl.GetSwitchValueASCII(switches::kEnableFeatures),
            kStartupOptimizationEnableFeatures);
  EXPECT_EQ(fresh_cl.GetSwitchValueASCII(switches::kDisableFeatures),
            kInitialWebUISpecificDisableFeatures);
}

TEST_F(InitialWebUIFeaturesSwitchTest, IgnoredWhenAbsentOrInvalid) {
  const std::optional<std::string_view> values[] = {std::nullopt, "",
                                                    "invalid"};
  for (const auto& value : values) {
    base::CommandLine cl(base::CommandLine::NO_PROGRAM);
    if (value.has_value()) {
      cl.AppendSwitchASCII(switches::kInitialWebUIFeatures, *value);
    }

    ExpandInitialWebUIFeaturesSwitch(cl);

    EXPECT_FALSE(cl.HasSwitch(switches::kEnableFeatures));
    EXPECT_FALSE(cl.HasSwitch(switches::kDisableFeatures));
  }
}

TEST_F(InitialWebUIFeaturesSwitchTest, FeatureListEntriesAreValid) {
  std::set<std::string> seen_names_lower;
  auto validate_list = [&](base::span<const InitialWebUIFeature> list) {
    std::string prev_name_lower;
    for (const auto& entry : list) {
      EXPECT_FALSE(entry.name.empty());
      EXPECT_NE(entry.name, "WebUILocationBar");
      EXPECT_NE(entry.name, "WebUIToolbar");
      // Reject `--enable-features` syntax delimiters
      // (`Feature<Study.Group:k/v`,
      // `*` default-override prefix, `,` entry separator) and whitespace so
      // joining the feature lists cannot corrupt the flag string.
      EXPECT_EQ(entry.name.find_first_of(",:<.*/ \t\r\n"),
                std::string_view::npos)
          << entry.name;
      const std::string name_lower = base::ToLowerASCII(entry.name);
      EXPECT_LT(prev_name_lower, name_lower) << entry.name;
      EXPECT_TRUE(seen_names_lower.insert(name_lower).second) << entry.name;
      prev_name_lower = name_lower;

      std::string prev_param_lower;
      for (const auto& param : entry.params) {
        EXPECT_FALSE(param.name.empty()) << entry.name;
        EXPECT_FALSE(param.value.empty()) << entry.name << ":" << param.name;
        EXPECT_EQ(param.name.find_first_of(",:/ \t\r\n"),
                  std::string_view::npos)
            << entry.name << ":" << param.name;
        EXPECT_EQ(param.value.find_first_of(",:/ \t\r\n"),
                  std::string_view::npos)
            << entry.name << ":" << param.name << "=" << param.value;
        const std::string param_lower = base::ToLowerASCII(param.name);
        EXPECT_LT(prev_param_lower, param_lower)
            << entry.name << ":" << param.name;
        prev_param_lower = param_lower;
      }
    }
  };
  validate_list(kInitialWebUISpecificFeatures);
  validate_list(kStartupOptimizationFeatures);

  // Isolate global FieldTrialParamAssociator state updated by
  // AssociateFieldTrialParamsFromString() below.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithNullFeatureAndFieldTrialLists();
  base::FieldTrialList field_trial_list;

  constexpr size_t kTotalFeatures = kInitialWebUISpecificFeatures.size() +
                                    kStartupOptimizationFeatures.size();

  const auto startup_opt_entries = base::FeatureList::SplitFeatureListString(
      kStartupOptimizationEnableFeatures);
  ASSERT_EQ(startup_opt_entries.size(), kStartupOptimizationFeatures.size());

  const auto initial_enable_entries =
      base::FeatureList::SplitFeatureListString(kInitialWebUIEnableFeatures);
  ASSERT_EQ(initial_enable_entries.size(), kTotalFeatures);

  const auto toolbar_enable_entries =
      base::FeatureList::SplitFeatureListString(kWebUIToolbarEnableFeatures);
  ASSERT_EQ(toolbar_enable_entries.size(), kTotalFeatures + 1);
  EXPECT_EQ(toolbar_enable_entries.back(), "WebUIToolbar");

  const auto toolbar_disable_entries =
      base::FeatureList::SplitFeatureListString(kWebUIToolbarDisableFeatures);
  ASSERT_EQ(toolbar_disable_entries.size(), kTotalFeatures + 2);
  EXPECT_EQ(toolbar_disable_entries[kTotalFeatures], "WebUILocationBar");
  EXPECT_EQ(toolbar_disable_entries[kTotalFeatures + 1], "WebUIToolbar");

  const auto specific_disable_entries =
      base::FeatureList::SplitFeatureListString(
          kInitialWebUISpecificDisableFeatures);
  ASSERT_EQ(specific_disable_entries.size(),
            kInitialWebUISpecificFeatures.size() + 2);
  EXPECT_EQ(specific_disable_entries[kInitialWebUISpecificFeatures.size()],
            "WebUILocationBar");
  EXPECT_EQ(specific_disable_entries[kInitialWebUISpecificFeatures.size() + 1],
            "WebUIToolbar");

  // Verify every entry in `kInitialWebUIEnableFeatures` and
  // `kStartupOptimizationEnableFeatures` parses cleanly and has `:key/value`
  // parameters accepted by `AssociateFieldTrialParamsFromString()` (which
  // `InitFromCommandLine()` only checks via `DCHECK`).
  auto feature_at = [](size_t i) -> const InitialWebUIFeature& {
    return i < kStartupOptimizationFeatures.size()
               ? kStartupOptimizationFeatures[i]
               : kInitialWebUISpecificFeatures[i - kStartupOptimizationFeatures
                                                       .size()];
  };
  for (size_t i = 0; i < kTotalFeatures; ++i) {
    const std::string_view entry = initial_enable_entries[i];
    EXPECT_EQ(toolbar_enable_entries[i], entry);
    EXPECT_EQ(toolbar_disable_entries[i], feature_at(i).name);
    if (i < kStartupOptimizationFeatures.size()) {
      EXPECT_EQ(startup_opt_entries[i], entry);
    } else {
      EXPECT_EQ(
          specific_disable_entries[i - kStartupOptimizationFeatures.size()],
          feature_at(i).name);
    }

    std::string name, study, group, params;
    ASSERT_TRUE(base::FeatureList::ParseEnableFeatureString(
        entry, &name, &study, &group, &params))
        << entry;
    EXPECT_EQ(name, feature_at(i).name);
    if (!params.empty()) {
      EXPECT_TRUE(base::AssociateFieldTrialParamsFromString(
          study + "." + group + ":" + params, &base::UnescapeValue))
          << entry;
    }
  }
}

}  // namespace

}  // namespace webui_toolbar
