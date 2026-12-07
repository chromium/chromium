// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/content_settings/core/browser/content_settings_observable_provider.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/scoped_observation.h"
#include "components/content_settings/core/browser/content_settings_rule.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace content_settings {
namespace {

class TestObservableProvider : public ObservableProvider {
 public:
  TestObservableProvider() = default;
  ~TestObservableProvider() override = default;

  std::unique_ptr<RuleIterator> GetRuleIterator(
      ContentSettingsType content_type,
      bool off_the_record) const override {
    return nullptr;
  }

  bool SetWebsiteSetting(
      const ContentSettingsPattern& primary_pattern,
      const ContentSettingsPattern& secondary_pattern,
      ContentSettingsType content_type,
      const base::Value& value,
      const ContentSettingConstraints& constraints) override {
    return false;
  }

  void ClearAllContentSettingsRules(ContentSettingsType content_type) override {
  }

  void ShutdownOnUIThread() override { RemoveAllObservers(); }

  using ObservableProvider::NotifyObservers;
};

class TypeSetCallbackObserver : public Observer {
 public:
  using Callback = base::OnceCallback<void(const ContentSettingsPattern&,
                                           const ContentSettingsPattern&,
                                           ContentSettingsTypeSet)>;

  TypeSetCallbackObserver(ObservableProvider* provider, Callback callback)
      : callback_(std::move(callback)) {
    observation_.Observe(provider);
  }

  void OnContentSettingChanged(
      const ContentSettingsPattern& primary_pattern,
      const ContentSettingsPattern& secondary_pattern,
      ContentSettingsTypeSet content_type_set) override {
    if (callback_) {
      std::move(callback_).Run(primary_pattern, secondary_pattern,
                               content_type_set);
    }
  }

 private:
  Callback callback_;
  base::ScopedObservation<ObservableProvider, Observer> observation_{this};
};

class DeprecatedCallbackObserver : public Observer {
 public:
  using Callback = base::OnceCallback<void(const ContentSettingsPattern&,
                                           const ContentSettingsPattern&,
                                           ContentSettingsType)>;

  DeprecatedCallbackObserver(ObservableProvider* provider, Callback callback)
      : callback_(std::move(callback)) {
    observation_.Observe(provider);
  }

  void OnContentSettingChanged(const ContentSettingsPattern& primary_pattern,
                               const ContentSettingsPattern& secondary_pattern,
                               ContentSettingsType content_type) override {
    if (callback_) {
      std::move(callback_).Run(primary_pattern, secondary_pattern,
                               content_type);
    }
  }

 private:
  Callback callback_;
  base::ScopedObservation<ObservableProvider, Observer> observation_{this};
};

TEST(ContentSettingsObservableProviderTest,
     ObserverSelfDestroysDuringNotifyObservers) {
  TestObservableProvider provider;

  int modern_self_destroy_calls = 0;
  std::unique_ptr<TypeSetCallbackObserver> modern_self_destroying_observer;
  modern_self_destroying_observer = std::make_unique<TypeSetCallbackObserver>(
      &provider,
      base::BindOnce(
          [](std::unique_ptr<TypeSetCallbackObserver>* observer,
             int* call_count, const ContentSettingsPattern& primary_pattern,
             const ContentSettingsPattern& secondary_pattern,
             ContentSettingsTypeSet content_type_set) {
            EXPECT_TRUE(
                content_type_set.Contains(ContentSettingsType::COOKIES));
            ++(*call_count);
            observer->reset();
          },
          &modern_self_destroying_observer, &modern_self_destroy_calls));

  int deprecated_self_destroy_calls = 0;
  std::unique_ptr<DeprecatedCallbackObserver>
      deprecated_self_destroying_observer;
  deprecated_self_destroying_observer =
      std::make_unique<DeprecatedCallbackObserver>(
          &provider,
          base::BindOnce(
              [](std::unique_ptr<DeprecatedCallbackObserver>* observer,
                 int* call_count, const ContentSettingsPattern& primary_pattern,
                 const ContentSettingsPattern& secondary_pattern,
                 ContentSettingsType content_type) {
                EXPECT_EQ(content_type, ContentSettingsType::COOKIES);
                ++(*call_count);
                observer->reset();
              },
              &deprecated_self_destroying_observer,
              &deprecated_self_destroy_calls));

  int trailing_modern_calls = 0;
  TypeSetCallbackObserver trailing_modern_observer(
      &provider,
      base::BindOnce(
          [](int* call_count, const ContentSettingsPattern& primary_pattern,
             const ContentSettingsPattern& secondary_pattern,
             ContentSettingsTypeSet content_type_set) {
            EXPECT_TRUE(
                content_type_set.Contains(ContentSettingsType::COOKIES));
            ++(*call_count);
          },
          &trailing_modern_calls));

  int trailing_deprecated_calls = 0;
  DeprecatedCallbackObserver trailing_deprecated_observer(
      &provider,
      base::BindOnce(
          [](int* call_count, const ContentSettingsPattern& primary_pattern,
             const ContentSettingsPattern& secondary_pattern,
             ContentSettingsType content_type) {
            EXPECT_EQ(content_type, ContentSettingsType::COOKIES);
            ++(*call_count);
          },
          &trailing_deprecated_calls));

  provider.NotifyObservers(ContentSettingsPattern::Wildcard(),
                           ContentSettingsPattern::Wildcard(),
                           ContentSettingsType::COOKIES);

  EXPECT_EQ(modern_self_destroy_calls, 1);
  EXPECT_EQ(deprecated_self_destroy_calls, 1);
  EXPECT_EQ(trailing_modern_calls, 1);
  EXPECT_EQ(trailing_deprecated_calls, 1);
  EXPECT_EQ(modern_self_destroying_observer, nullptr);
  EXPECT_EQ(deprecated_self_destroying_observer, nullptr);
}

TEST(ContentSettingsObservableProviderTest,
     DefaultImplementationForwardsDefaultTypeToDeprecatedOverload) {
  TestObservableProvider provider;

  int modern_calls = 0;
  TypeSetCallbackObserver modern_observer(
      &provider,
      base::BindOnce(
          [](int* call_count, const ContentSettingsPattern& primary_pattern,
             const ContentSettingsPattern& secondary_pattern,
             ContentSettingsTypeSet content_type_set) {
            EXPECT_TRUE(content_type_set.ContainsAllTypes());
            ++(*call_count);
          },
          &modern_calls));

  int deprecated_calls = 0;
  DeprecatedCallbackObserver deprecated_observer(
      &provider,
      base::BindOnce(
          [](int* call_count, const ContentSettingsPattern& primary_pattern,
             const ContentSettingsPattern& secondary_pattern,
             ContentSettingsType content_type) {
            EXPECT_EQ(content_type, ContentSettingsType::DEFAULT);
            ++(*call_count);
          },
          &deprecated_calls));

  provider.NotifyObservers(ContentSettingsPattern::Wildcard(),
                           ContentSettingsPattern::Wildcard(),
                           ContentSettingsType::DEFAULT);

  EXPECT_EQ(modern_calls, 1);
  EXPECT_EQ(deprecated_calls, 1);
}

}  // namespace
}  // namespace content_settings
