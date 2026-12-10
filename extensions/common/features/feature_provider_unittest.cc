// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/common/features/feature_provider.h"

#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/test/gtest_util.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/features/complex_feature.h"
#include "extensions/common/features/feature.h"
#include "extensions/common/features/simple_feature.h"
#include "extensions/common/manifest.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/test/test_context_data.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace extensions {

namespace {

constexpr char kRegistryFeatureName[] = "feature";
constexpr SimpleFeatureData kRegistryFeatureData = {
    .feature = {.name = kRegistryFeatureName}};

}  // namespace

// Tests that a real manifest feature is available for the correct types of
// extensions and apps.
TEST(FeatureProviderTest, ManifestFeatureTypes) {
  // NOTE: This feature cannot have multiple rules, otherwise it is not a
  // SimpleFeature.
  const SimpleFeature* feature = static_cast<const SimpleFeature*>(
      FeatureProvider::GetManifestFeature("description"));
  ASSERT_TRUE(feature);
  const base::span<const Manifest::Type> extension_types =
      feature->extension_types();
  EXPECT_EQ(8u, extension_types.size());
  EXPECT_EQ(1, std::ranges::count(extension_types, Manifest::Type::kExtension));
  EXPECT_EQ(1, std::ranges::count(extension_types,
                                  Manifest::Type::kLegacyPackagedApp));
  EXPECT_EQ(1,
            std::ranges::count(extension_types, Manifest::Type::kPlatformApp));
  EXPECT_EQ(1, std::ranges::count(extension_types, Manifest::Type::kHostedApp));
  EXPECT_EQ(1, std::ranges::count(extension_types, Manifest::Type::kTheme));
  EXPECT_EQ(1,
            std::ranges::count(extension_types, Manifest::Type::kSharedModule));
  EXPECT_EQ(1, std::ranges::count(extension_types,
                                  Manifest::Type::kLoginScreenExtension));
  EXPECT_EQ(1, std::ranges::count(extension_types,
                                  Manifest::Type::kChromeOSSystemExtension));
}

TEST(FeatureProviderTest, GetManifestFeatureWithNonNullTerminatedStringView) {
  const std::string name_with_suffix = "description!";
  const std::string_view name(name_with_suffix.data(),
                              name_with_suffix.size() - 1);

  EXPECT_TRUE(FeatureProvider::GetManifestFeature(name));
}

// Tests that real manifest features have the correct availability for an
// extension.
TEST(FeatureProviderTest, ManifestFeatureAvailability) {
  const FeatureProvider* provider = FeatureProvider::GetManifestFeatures();

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("test extension").Build();

  const Feature* feature = provider->GetFeature("description");
  EXPECT_EQ(Feature::AvailabilityResult::kIsAvailable,
            feature
                ->IsAvailableToContext(extension.get(),
                                       mojom::ContextType::kUnspecified, GURL(),
                                       kUnspecifiedContextId, TestContextData())
                .result());

  // This is a generic extension, so an app-only feature isn't allowed.
  feature = provider->GetFeature("app.background");
  ASSERT_TRUE(feature);
  EXPECT_EQ(Feature::AvailabilityResult::kInvalidType,
            feature
                ->IsAvailableToContext(extension.get(),
                                       mojom::ContextType::kUnspecified, GURL(),
                                       kUnspecifiedContextId, TestContextData())
                .result());

  // A feature not listed in the manifest isn't allowed.
  feature = provider->GetFeature("background");
  ASSERT_TRUE(feature);
  EXPECT_EQ(Feature::AvailabilityResult::kNotPresent,
            feature
                ->IsAvailableToContext(extension.get(),
                                       mojom::ContextType::kUnspecified, GURL(),
                                       kUnspecifiedContextId, TestContextData())
                .result());
}

TEST(FeatureProviderTest, ManifestFeatureAvailableToExtension) {
  const FeatureProvider* provider = FeatureProvider::GetManifestFeatures();

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("test extension").Build();

  const Feature* feature = provider->GetFeature("description");
  ASSERT_TRUE(feature);
  EXPECT_EQ(Feature::AvailabilityResult::kIsAvailable,
            feature->IsAvailableToExtension(extension.get()).result());

  // This is a generic extension, so an app-only feature isn't allowed.
  feature = provider->GetFeature("app.background");
  ASSERT_TRUE(feature);
  EXPECT_EQ(Feature::AvailabilityResult::kInvalidType,
            feature->IsAvailableToExtension(extension.get()).result());

  // Features not listed in the manifest aren't allowed.
  feature = provider->GetFeature("background");
  ASSERT_TRUE(feature);
  EXPECT_EQ(Feature::AvailabilityResult::kNotPresent,
            feature->IsAvailableToExtension(extension.get()).result());

  feature = provider->GetFeature("background.service_worker");
  ASSERT_TRUE(feature);
  EXPECT_EQ(Feature::AvailabilityResult::kNotPresent,
            feature->IsAvailableToExtension(extension.get()).result());

  // Both top-level and dotted manifest keys are available when present.
  scoped_refptr<const Extension> extension_with_background =
      ExtensionBuilder("with background")
          .SetBackgroundContext(
              ExtensionBuilder::BackgroundContext::SERVICE_WORKER)
          .Build();

  feature = provider->GetFeature("background");
  ASSERT_TRUE(feature);
  EXPECT_EQ(Feature::AvailabilityResult::kIsAvailable,
            feature->IsAvailableToExtension(extension_with_background.get())
                .result());

  feature = provider->GetFeature("background.service_worker");
  ASSERT_TRUE(feature);
  EXPECT_EQ(Feature::AvailabilityResult::kIsAvailable,
            feature->IsAvailableToExtension(extension_with_background.get())
                .result());
}

TEST(FeatureProviderTest, ManifestFeatureDependencyAvailableToExtension) {
  static constexpr auto kBackgroundDependency =
      std::to_array<std::string_view>({"manifest:background"});
  static constexpr auto kServiceWorkerDependency =
      std::to_array<std::string_view>({"manifest:background.service_worker"});
  static constexpr SimpleFeatureData kBackgroundDependentData = {
      .config = {.dependencies = StaticSpan(kBackgroundDependency)}};
  static constexpr SimpleFeatureData kServiceWorkerDependentData = {
      .config = {.dependencies = StaticSpan(kServiceWorkerDependency)}};
  SimpleFeature background_dependent{
      StaticFeatureData(kBackgroundDependentData)};
  SimpleFeature service_worker_dependent{
      StaticFeatureData(kServiceWorkerDependentData)};

  static constexpr auto kAppBackgroundDependency =
      std::to_array<std::string_view>({"manifest:app.background"});
  static constexpr auto kComplexFeatures = std::to_array<SimpleFeatureData>({
      {.config = {.dependencies = StaticSpan(kAppBackgroundDependency)}},
      {.config = {.dependencies = StaticSpan(kBackgroundDependency)}},
  });
  static constexpr ComplexFeatureData kComplexData = {
      .features = StaticSpan(kComplexFeatures),
      .feature_type = ComplexFeatureType::kSimple,
  };
  ComplexFeature complex_dependent{StaticFeatureData(kComplexData)};

  scoped_refptr<const Extension> extension_without_background =
      ExtensionBuilder("without background").Build();
  scoped_refptr<const Extension> extension_with_background =
      ExtensionBuilder("with background")
          .SetBackgroundContext(
              ExtensionBuilder::BackgroundContext::SERVICE_WORKER)
          .Build();

  EXPECT_EQ(Feature::AvailabilityResult::kNotPresent,
            background_dependent
                .IsAvailableToExtension(extension_without_background.get())
                .result());
  EXPECT_EQ(Feature::AvailabilityResult::kIsAvailable,
            background_dependent
                .IsAvailableToExtension(extension_with_background.get())
                .result());

  EXPECT_EQ(Feature::AvailabilityResult::kNotPresent,
            service_worker_dependent
                .IsAvailableToExtension(extension_without_background.get())
                .result());
  EXPECT_EQ(Feature::AvailabilityResult::kIsAvailable,
            service_worker_dependent
                .IsAvailableToExtension(extension_with_background.get())
                .result());

  EXPECT_EQ(Feature::AvailabilityResult::kInvalidType,
            complex_dependent
                .IsAvailableToExtension(extension_without_background.get())
                .result());
  EXPECT_EQ(
      Feature::AvailabilityResult::kIsAvailable,
      complex_dependent.IsAvailableToExtension(extension_with_background.get())
          .result());
}

// Tests that chrome_url_overrides.keyboard and activationmessage are only
// available to component extensions on ChromeOS.
TEST(FeatureProviderTest, ChromeUrlOverridesKeyboardAvailability) {
  const FeatureProvider* provider = FeatureProvider::GetManifestFeatures();
  ASSERT_TRUE(provider);

  for (const char* name : {"chrome_url_overrides.keyboard",
                           "chrome_url_overrides.activationmessage"}) {
    SCOPED_TRACE(name);
    const Feature* feature = provider->GetFeature(name);
    ASSERT_TRUE(feature);

    // Non-component location should not be available on ChromeOS.
    EXPECT_EQ(Feature::AvailabilityResult::kInvalidLocation,
              feature
                  ->IsAvailableToManifest(
                      HashedExtensionId(), Manifest::Type::kExtension,
                      mojom::ManifestLocation::kInternal, 3,
                      Feature::CHROMEOS_PLATFORM, kUnspecifiedContextId)
                  .result());

    // Component location on ChromeOS should be available.
    EXPECT_EQ(Feature::AvailabilityResult::kIsAvailable,
              feature
                  ->IsAvailableToManifest(
                      HashedExtensionId(), Manifest::Type::kExtension,
                      mojom::ManifestLocation::kComponent, 3,
                      Feature::CHROMEOS_PLATFORM, kUnspecifiedContextId)
                  .result());

    // Component location on other platforms should not be available.
    EXPECT_EQ(Feature::AvailabilityResult::kInvalidPlatform,
              feature
                  ->IsAvailableToManifest(
                      HashedExtensionId(), Manifest::Type::kExtension,
                      mojom::ManifestLocation::kComponent, 3,
                      Feature::LINUX_PLATFORM, kUnspecifiedContextId)
                  .result());
  }
}

// Tests that a real permission feature is available for the correct types of
// extensions and apps.
TEST(FeatureProviderTest, PermissionFeatureTypes) {
  // NOTE: This feature cannot have multiple rules, otherwise it is not a
  // SimpleFeature.
  const SimpleFeature* feature = static_cast<const SimpleFeature*>(
      FeatureProvider::GetPermissionFeature("alarms"));
  ASSERT_TRUE(feature);
  const base::span<const Manifest::Type> extension_types =
      feature->extension_types();
  EXPECT_EQ(3u, extension_types.size());
  EXPECT_EQ(1, std::ranges::count(extension_types, Manifest::Type::kExtension));
  EXPECT_EQ(1, std::ranges::count(extension_types,
                                  Manifest::Type::kLegacyPackagedApp));
  EXPECT_EQ(1,
            std::ranges::count(extension_types, Manifest::Type::kPlatformApp));
}

// Tests that real permission features have the correct availability for an app.
TEST(FeatureProviderTest, PermissionFeatureAvailability) {
  const FeatureProvider* provider = FeatureProvider::GetPermissionFeatures();

  scoped_refptr<const Extension> app =
      ExtensionBuilder("test app", ExtensionBuilder::Type::PLATFORM_APP)
          .AddAPIPermission("power")
          .Build();
  ASSERT_TRUE(app->is_platform_app());

  // A permission requested in the manifest is available.
  const Feature* feature = provider->GetFeature("power");
  EXPECT_EQ(Feature::AvailabilityResult::kIsAvailable,
            feature
                ->IsAvailableToContext(app.get(),
                                       mojom::ContextType::kUnspecified, GURL(),
                                       kUnspecifiedContextId, TestContextData())
                .result());

  // A permission only available to allowlisted extensions returns availability
  // AvailabilityResult::kNotFoundInAllowlist.
  // bluetoothPrivate is unsupported in desktop-android build.
#if BUILDFLAG(ENABLE_EXTENSIONS)
  feature = provider->GetFeature("bluetoothPrivate");
  ASSERT_TRUE(feature);
  EXPECT_EQ(Feature::AvailabilityResult::kNotFoundInAllowlist,
            feature
                ->IsAvailableToContext(app.get(),
                                       mojom::ContextType::kUnspecified, GURL(),
                                       kUnspecifiedContextId, TestContextData())
                .result());
#endif

  // A permission that isn't part of the manifest returns
  // AvailabilityResult::kNotPresent.
  feature = provider->GetFeature("unlimitedStorage");
  ASSERT_TRUE(feature);
  EXPECT_EQ(Feature::AvailabilityResult::kNotPresent,
            feature
                ->IsAvailableToContext(app.get(),
                                       mojom::ContextType::kUnspecified, GURL(),
                                       kUnspecifiedContextId, TestContextData())
                .result());
}

TEST(FeatureProviderTest, GetChildren) {
  static constexpr SimpleFeatureData kParent = {.feature = {.name = "parent"}};
  static constexpr SimpleFeatureData kChild = {
      .feature = {.name = "parent.child"}};
  static constexpr SimpleFeatureData kGrandchild = {
      .feature = {.name = "parent.child.grandchild"}};
  static constexpr SimpleFeatureData kOtherGrandchild = {
      .feature = {.name = "parent.other_child.other_grandchild"}};
  static constexpr SimpleFeatureData kUnparentedChild = {
      .feature = {.name = "parent.unparented_child", .no_parent = true}};

  SimpleFeature parent_feature{StaticFeatureData(kParent)};
  SimpleFeature child_feature{StaticFeatureData(kChild)};
  SimpleFeature grandchild_feature{StaticFeatureData(kGrandchild)};
  SimpleFeature other_grandchild_feature{StaticFeatureData(kOtherGrandchild)};
  SimpleFeature unparented_child_feature{StaticFeatureData(kUnparentedChild)};
  std::array<Feature*, 5> features = {
      &parent_feature, &child_feature, &grandchild_feature,
      &other_grandchild_feature, &unparented_child_feature};
  FeatureProvider provider;
  provider.AddStaticFeatures(features);

  const Feature* parent = provider.GetFeature("parent");
  ASSERT_TRUE(parent);
  std::vector<const Feature*> children = provider.GetChildren(*parent);
  std::set<std::string> children_names;
  for (const Feature* child : children)
    children_names.emplace(child->name());
  EXPECT_THAT(children_names, testing::UnorderedElementsAre(
                                  "parent.child", "parent.child.grandchild",
                                  "parent.other_child.other_grandchild"));
}

TEST(FeatureProviderTest, StaticFeaturesAreNotOwned) {
  SimpleFeature feature{StaticFeatureData(kRegistryFeatureData)};
  std::array<Feature*, 1> features = {&feature};

  {
    FeatureProvider provider;
    provider.AddStaticFeatures(features);
    EXPECT_EQ(&feature, provider.GetFeature(kRegistryFeatureName));
  }

  EXPECT_EQ(kRegistryFeatureName, feature.name());
}

TEST(FeatureProviderTest, GetAllFeaturesReturnsRegisteredFeatures) {
  SimpleFeature feature{StaticFeatureData(kRegistryFeatureData)};
  std::array<Feature*, 1> features = {&feature};
  FeatureProvider provider;
  provider.AddStaticFeatures(features);

  FeatureSpan registry = provider.GetAllFeatures();
  ASSERT_EQ(1u, registry.size());
  EXPECT_EQ(&feature, registry[0]);
}

TEST(FeatureProviderTest, AddStaticFeaturesMergesTablesByName) {
  static constexpr SimpleFeatureData kA = {.feature = {.name = "a"}};
  static constexpr SimpleFeatureData kB = {.feature = {.name = "b"}};
  static constexpr SimpleFeatureData kBChild = {.feature = {.name = "b.c"}};
  static constexpr SimpleFeatureData kD = {.feature = {.name = "d"}};
  static constexpr SimpleFeatureData kE = {.feature = {.name = "e"}};

  SimpleFeature a{StaticFeatureData(kA)};
  SimpleFeature b{StaticFeatureData(kB)};
  SimpleFeature b_child{StaticFeatureData(kBChild)};
  SimpleFeature d{StaticFeatureData(kD)};
  SimpleFeature e{StaticFeatureData(kE)};
  std::array<Feature*, 3> first_layer = {&b, &d, &e};
  std::array<Feature*, 2> second_layer = {&a, &b_child};

  FeatureProvider provider;
  provider.ReserveStaticFeatures(first_layer.size() + second_layer.size());
  provider.AddStaticFeatures(first_layer);
  provider.AddStaticFeatures(second_layer);

  std::vector<std::string_view> names;
  for (const Feature* feature : provider.GetAllFeatures()) {
    names.push_back(feature->name());
  }
  EXPECT_THAT(names, testing::ElementsAre("a", "b", "b.c", "d", "e"));
  EXPECT_EQ(&b, provider.GetParent(b_child));
  EXPECT_EQ(&e, provider.GetFeature("e"));
  EXPECT_FALSE(provider.GetFeature("c"));
}

TEST(FeatureProviderTest, GetParent) {
  static constexpr SimpleFeatureData kA = {.feature = {.name = "a"}};
  static constexpr SimpleFeatureData kAB = {.feature = {.name = "a.b"}};
  static constexpr SimpleFeatureData kABC = {.feature = {.name = "a.b.c"}};
  static constexpr SimpleFeatureData kANoParent = {
      .feature = {.name = "a.no_parent", .no_parent = true}};
  static constexpr SimpleFeatureData kXY = {.feature = {.name = "x.y"}};

  SimpleFeature a{StaticFeatureData(kA)};
  SimpleFeature a_b{StaticFeatureData(kAB)};
  SimpleFeature a_b_c{StaticFeatureData(kABC)};
  SimpleFeature a_no_parent{StaticFeatureData(kANoParent)};
  SimpleFeature x_y{StaticFeatureData(kXY)};
  std::array<Feature*, 5> features = {&a, &a_b, &a_b_c, &a_no_parent, &x_y};
  FeatureProvider provider;
  provider.AddStaticFeatures(features);

  EXPECT_FALSE(provider.GetParent(a));
  EXPECT_EQ(&a, provider.GetParent(a_b));
  // Only the immediate parent is returned, not the root.
  EXPECT_EQ(&a_b, provider.GetParent(a_b_c));
  EXPECT_FALSE(provider.GetParent(a_no_parent));
  // The parent name is not registered.
  EXPECT_FALSE(provider.GetParent(x_y));
}

TEST(FeatureProviderDeathTest, DuplicateFeatureAcrossTables) {
  SimpleFeature first{StaticFeatureData(kRegistryFeatureData)};
  SimpleFeature second{StaticFeatureData(kRegistryFeatureData)};
  std::array<Feature*, 1> first_layer = {&first};
  std::array<Feature*, 1> second_layer = {&second};

  FeatureProvider provider;
  provider.AddStaticFeatures(first_layer);
  EXPECT_CHECK_DEATH_WITH(provider.AddStaticFeatures(second_layer),
                          "Duplicate feature registration");
}

TEST(FeatureProviderDeathTest, DuplicateFeatureBetweenExistingFeatures) {
  static constexpr SimpleFeatureData kA = {.feature = {.name = "a"}};
  static constexpr SimpleFeatureData kB = {.feature = {.name = "b"}};
  static constexpr SimpleFeatureData kC = {.feature = {.name = "c"}};
  SimpleFeature a{StaticFeatureData(kA)};
  SimpleFeature b{StaticFeatureData(kB)};
  SimpleFeature other_b{StaticFeatureData(kB)};
  SimpleFeature c{StaticFeatureData(kC)};
  std::array<Feature*, 3> first_layer = {&a, &b, &c};
  std::array<Feature*, 1> second_layer = {&other_b};

  FeatureProvider provider;
  provider.AddStaticFeatures(first_layer);
  EXPECT_CHECK_DEATH_WITH(provider.AddStaticFeatures(second_layer),
                          "Duplicate feature registration");
}

TEST(FeatureProviderDeathTest, UnorderedTable) {
  static constexpr SimpleFeatureData kA = {.feature = {.name = "a"}};
  static constexpr SimpleFeatureData kB = {.feature = {.name = "b"}};
  SimpleFeature a{StaticFeatureData(kA)};
  SimpleFeature b{StaticFeatureData(kB)};
  std::array<Feature*, 2> features = {&b, &a};

  FeatureProvider provider;
  EXPECT_CHECK_DEATH_WITH(provider.AddStaticFeatures(features),
                          "not strictly ordered");
}

}  // namespace extensions
