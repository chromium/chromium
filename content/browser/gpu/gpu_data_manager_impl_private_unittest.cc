// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/gpu/gpu_data_manager_impl_private.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "build/chromecast_buildflags.h"
#include "content/public/browser/gpu_data_manager_observer.h"
#include "content/public/common/content_switches.h"
#include "gpu/command_buffer/service/gpu_switches.h"
#include "gpu/config/gpu_domain_guilt.h"
#include "gpu/config/gpu_feature_type.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_info.h"
#include "gpu/config/gpu_preferences.h"
#include "gpu/config/gpu_switches.h"
#include "gpu/ipc/common/memory_stats.h"
#include "gpu/vulkan/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gl/gl_features.h"
#include "ui/gl/gl_switches.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace content {
namespace {

bool PlatformSupportsVulkanCompositing() {
#if BUILDFLAG(IS_OZONE)
  return !ui::OzonePlatform::IsInitialized() ||
         ui::OzonePlatform::GetInstance()
             ->GetPlatformProperties()
             .supports_vulkan_compositing;
#else
  return true;
#endif
}

class TestObserver : public GpuDataManagerObserver {
 public:
  TestObserver() {}
  ~TestObserver() override {}

  bool gpu_info_updated() const { return gpu_info_updated_; }

  void OnGpuInfoUpdate() override { gpu_info_updated_ = true; }

  void Reset() {
    gpu_info_updated_ = false;
  }

 private:
  bool gpu_info_updated_ = false;
};

static base::Time GetTimeForTesting() {
  return base::Time::FromSecondsSinceUnixEpoch(1000);
}

static GURL GetDomain1ForTesting() {
  return GURL("http://foo.com/");
}

static GURL GetDomain1URL1ForTesting() {
  return GURL("http://foo.com/url1");
}

static GURL GetDomain1URL2ForTesting() {
  return GURL("http://foo.com/url2");
}

static GURL GetDomain2ForTesting() {
  return GURL("http://bar.com/");
}

static GURL GetDomain3ForTesting() {
  return GURL("http://baz.com/");
}

static GURL GetDomain4ForTesting() {
  return GURL("http://yabba.com/");
}

[[maybe_unused]] gpu::GpuFeatureInfo GetGpuFeatureInfoWithOneDisabled(
    gpu::GpuFeatureType disabled_feature) {
  gpu::GpuFeatureInfo gpu_feature_info;
  for (auto& status : gpu_feature_info.status_values)
    status = gpu::GpuFeatureStatus::kGpuFeatureStatusEnabled;
  gpu_feature_info.status_values[disabled_feature] =
      gpu::GpuFeatureStatus::kGpuFeatureStatusDisabled;
  return gpu_feature_info;
}

}  // namespace

class GpuDataManagerImplPrivateTest : public testing::Test {
 public:
  GpuDataManagerImplPrivateTest() {}
  ~GpuDataManagerImplPrivateTest() override {}

 protected:
  // scoped_ptr doesn't work with GpuDataManagerImpl because its
  // destructor is private. GpuDataManagerImplPrivateTest is however a friend
  // so we can make a little helper class here.
  class ScopedGpuDataManagerImpl {
   public:
    ScopedGpuDataManagerImpl() { EXPECT_TRUE(impl_.private_.get()); }

    ScopedGpuDataManagerImpl(const ScopedGpuDataManagerImpl&) = delete;
    ScopedGpuDataManagerImpl& operator=(const ScopedGpuDataManagerImpl&) =
        delete;

    ~ScopedGpuDataManagerImpl() = default;

    GpuDataManagerImpl* get() { return &impl_; }
    GpuDataManagerImpl* operator->() { return &impl_; }

   private:
    GpuDataManagerImpl impl_;
  };

  // We want to test the code path where GpuDataManagerImplPrivate is created
  // in the GpuDataManagerImpl constructor.
  class ScopedGpuDataManagerImplPrivate {
   public:
    ScopedGpuDataManagerImplPrivate() { EXPECT_TRUE(impl_.private_.get()); }

    ScopedGpuDataManagerImplPrivate(const ScopedGpuDataManagerImplPrivate&) =
        delete;
    ScopedGpuDataManagerImplPrivate& operator=(
        const ScopedGpuDataManagerImplPrivate&) = delete;

    ~ScopedGpuDataManagerImplPrivate() = default;

    // NO_THREAD_SAFETY_ANALYSIS should be fine below, because unit tests
    // pinky-promise to only run single-threaded.
    GpuDataManagerImplPrivate* get() NO_THREAD_SAFETY_ANALYSIS {
      return impl_.private_.get();
    }
    GpuDataManagerImplPrivate* operator->() NO_THREAD_SAFETY_ANALYSIS {
      return impl_.private_.get();
    }

   private:
    GpuDataManagerImpl impl_;
  };

  base::Time JustBeforeExpiration(const GpuDataManagerImplPrivate* manager);
  base::Time JustAfterExpiration(const GpuDataManagerImplPrivate* manager);
  void TestBlockingDomainFrom3DAPIs(gpu::DomainGuilt guilt_level);
  void TestUnblockingDomainFrom3DAPIs(gpu::DomainGuilt guilt_level);

  base::test::SingleThreadTaskEnvironment task_environment_;
};

class GpuDataManagerImplPrivateTestP
    : public GpuDataManagerImplPrivateTest,
      public testing::WithParamInterface<gpu::DomainGuilt> {};

// We use new method instead of GetInstance() method because we want
// each test to be independent of each other.

TEST_F(GpuDataManagerImplPrivateTest, GpuInfoUpdate) {
  ScopedGpuDataManagerImpl manager;

  TestObserver observer;
  manager->AddObserver(&observer);

  {
    base::RunLoop run_loop;
    run_loop.RunUntilIdle();
  }
  EXPECT_FALSE(observer.gpu_info_updated());

  gpu::GPUInfo gpu_info;
  manager->UpdateGpuInfo(gpu_info, std::nullopt);
  {
    base::RunLoop run_loop;
    run_loop.RunUntilIdle();
  }
  EXPECT_TRUE(observer.gpu_info_updated());
}

base::Time GpuDataManagerImplPrivateTest::JustBeforeExpiration(
    const GpuDataManagerImplPrivate* manager) {
  return GetTimeForTesting() + manager->GetDomainBlockingExpirationPeriod() -
         base::Milliseconds(3);
}

base::Time GpuDataManagerImplPrivateTest::JustAfterExpiration(
    const GpuDataManagerImplPrivate* manager) {
  return GetTimeForTesting() + manager->GetDomainBlockingExpirationPeriod() +
         base::Milliseconds(3);
}

TEST_P(GpuDataManagerImplPrivateTestP, SingleContextLossDoesNotBlockDomain) {
  ScopedGpuDataManagerImplPrivate manager;
  gpu::DomainGuilt guilt_level = GetParam();

  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain1ForTesting()}}, guilt_level,
                                        GetTimeForTesting());

  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kNotBlocked,
            manager->Are3DAPIsBlockedAtTime(GetDomain1ForTesting(),
                                            GetTimeForTesting()));
}

TEST_P(GpuDataManagerImplPrivateTestP, TwoContextLossesBlockDomain) {
  ScopedGpuDataManagerImplPrivate manager;
  gpu::DomainGuilt guilt_level = GetParam();

  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain1ForTesting()}}, guilt_level,
                                        GetTimeForTesting());
  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain1ForTesting()}}, guilt_level,
                                        GetTimeForTesting() + base::Seconds(1));

  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kBlocked,
            manager->Are3DAPIsBlockedAtTime(GetDomain1ForTesting(),
                                            GetTimeForTesting()));
}

TEST_P(GpuDataManagerImplPrivateTestP,
       TwoSimultaneousContextLossesDoNotBlockDomain) {
  ScopedGpuDataManagerImplPrivate manager;
  gpu::DomainGuilt guilt_level = GetParam();

  std::set<GURL> urls;
  urls.insert(GetDomain1URL1ForTesting());
  urls.insert(GetDomain1URL2ForTesting());

  manager->BlockDomainsFrom3DAPIsAtTime(urls, guilt_level, GetTimeForTesting());
  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kNotBlocked,
            manager->Are3DAPIsBlockedAtTime(GetDomain1ForTesting(),
                                            GetTimeForTesting()));
}

TEST_P(GpuDataManagerImplPrivateTestP, DomainBlockExpires) {
  ScopedGpuDataManagerImplPrivate manager;
  gpu::DomainGuilt guilt_level = GetParam();

  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain1ForTesting()}}, guilt_level,
                                        GetTimeForTesting());
  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain1ForTesting()}}, guilt_level,
                                        GetTimeForTesting() + base::Seconds(1));

  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kBlocked,
            manager->Are3DAPIsBlockedAtTime(
                GetDomain1ForTesting(), JustBeforeExpiration(manager.get())));
  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kNotBlocked,
            manager->Are3DAPIsBlockedAtTime(
                GetDomain1ForTesting(), JustAfterExpiration(manager.get())));
}

TEST_P(GpuDataManagerImplPrivateTestP, UnblockDomain) {
  ScopedGpuDataManagerImplPrivate manager;
  gpu::DomainGuilt guilt_level = GetParam();

  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain1ForTesting()}}, guilt_level,
                                        GetTimeForTesting());
  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain1ForTesting()}}, guilt_level,
                                        GetTimeForTesting() + base::Seconds(1));

  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kBlocked,
            manager->Are3DAPIsBlockedAtTime(GetDomain1ForTesting(),
                                            GetTimeForTesting()));
  manager->UnblockDomainFrom3DAPIs(GetDomain1ForTesting());
  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kNotBlocked,
            manager->Are3DAPIsBlockedAtTime(GetDomain1ForTesting(),
                                            GetTimeForTesting()));
}

TEST_P(GpuDataManagerImplPrivateTestP, Domain1DoesNotBlockDomain2) {
  ScopedGpuDataManagerImplPrivate manager;
  gpu::DomainGuilt guilt_level = GetParam();

  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain1ForTesting()}}, guilt_level,
                                        GetTimeForTesting());
  std::set<GURL> urls;
  urls.insert(GetDomain1ForTesting());
  urls.insert(GetDomain2ForTesting());
  manager->BlockDomainsFrom3DAPIsAtTime(urls, guilt_level,
                                        GetTimeForTesting() + base::Seconds(1));

  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kBlocked,
            manager->Are3DAPIsBlockedAtTime(GetDomain1ForTesting(),
                                            GetTimeForTesting()));
  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kNotBlocked,
            manager->Are3DAPIsBlockedAtTime(GetDomain2ForTesting(),
                                            GetTimeForTesting()));
}

TEST_P(GpuDataManagerImplPrivateTestP, UnblockingDomain1DoesNotUnblockDomain2) {
  ScopedGpuDataManagerImplPrivate manager;
  gpu::DomainGuilt guilt_level = GetParam();

  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain1ForTesting()}}, guilt_level,
                                        GetTimeForTesting());
  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain1ForTesting()}}, guilt_level,
                                        GetTimeForTesting() + base::Seconds(1));
  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain2ForTesting()}}, guilt_level,
                                        GetTimeForTesting() + base::Seconds(2));
  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain2ForTesting()}}, guilt_level,
                                        GetTimeForTesting() + base::Seconds(3));

  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kBlocked,
            manager->Are3DAPIsBlockedAtTime(GetDomain1ForTesting(),
                                            GetTimeForTesting()));
  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kBlocked,
            manager->Are3DAPIsBlockedAtTime(GetDomain2ForTesting(),
                                            GetTimeForTesting()));
  manager->UnblockDomainFrom3DAPIs(GetDomain1ForTesting());
  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kNotBlocked,
            manager->Are3DAPIsBlockedAtTime(GetDomain1ForTesting(),
                                            GetTimeForTesting()));
  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kBlocked,
            manager->Are3DAPIsBlockedAtTime(GetDomain2ForTesting(),
                                            GetTimeForTesting()));
}

TEST_P(GpuDataManagerImplPrivateTestP, SimultaneousContextLossDoesNotBlock) {
  ScopedGpuDataManagerImplPrivate manager;
  gpu::DomainGuilt guilt_level = GetParam();

  std::set<GURL> urls;
  urls.insert(GetDomain1ForTesting());
  urls.insert(GetDomain2ForTesting());
  urls.insert(GetDomain3ForTesting());

  manager->BlockDomainsFrom3DAPIsAtTime(urls, guilt_level, GetTimeForTesting());

  EXPECT_EQ(
      GpuDataManagerImplPrivate::DomainBlockStatus::kNotBlocked,
      manager->Are3DAPIsBlockedAtTime(GetDomain1ForTesting(),
                                      GetTimeForTesting() + base::Seconds(3)));
  EXPECT_EQ(
      GpuDataManagerImplPrivate::DomainBlockStatus::kNotBlocked,
      manager->Are3DAPIsBlockedAtTime(GetDomain2ForTesting(),
                                      GetTimeForTesting() + base::Seconds(3)));
  EXPECT_EQ(
      GpuDataManagerImplPrivate::DomainBlockStatus::kNotBlocked,
      manager->Are3DAPIsBlockedAtTime(GetDomain3ForTesting(),
                                      GetTimeForTesting() + base::Seconds(3)));
}

TEST_P(GpuDataManagerImplPrivateTestP, MultipleTDRsBlockAll) {
  ScopedGpuDataManagerImplPrivate manager;
  gpu::DomainGuilt guilt_level = GetParam();

  // TDR = Timeout Detection and Recovery.
  base::TimeDelta tdr_interval = base::Seconds(1);

  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain1ForTesting()}}, guilt_level,
                                        GetTimeForTesting());
  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain2ForTesting()}}, guilt_level,
                                        GetTimeForTesting() + tdr_interval);
  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain3ForTesting()}}, guilt_level,
                                        GetTimeForTesting() + 2 * tdr_interval);

  EXPECT_EQ(
      GpuDataManagerImplPrivate::DomainBlockStatus::kAllDomainsBlocked,
      manager->Are3DAPIsBlockedAtTime(GetDomain1ForTesting(),
                                      GetTimeForTesting() + 2 * tdr_interval));
  EXPECT_EQ(
      GpuDataManagerImplPrivate::DomainBlockStatus::kAllDomainsBlocked,
      manager->Are3DAPIsBlockedAtTime(GetDomain2ForTesting(),
                                      GetTimeForTesting() + 2 * tdr_interval));
  EXPECT_EQ(
      GpuDataManagerImplPrivate::DomainBlockStatus::kAllDomainsBlocked,
      manager->Are3DAPIsBlockedAtTime(GetDomain3ForTesting(),
                                      GetTimeForTesting() + 2 * tdr_interval));
}

TEST_P(GpuDataManagerImplPrivateTestP, MultipleTDRsExpire) {
  ScopedGpuDataManagerImplPrivate manager;
  gpu::DomainGuilt guilt_level = GetParam();

  // TDR = Timeout Detection and Recovery.
  base::TimeDelta tdr_interval = base::Seconds(1);

  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain1ForTesting()}}, guilt_level,
                                        GetTimeForTesting());
  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain2ForTesting()}}, guilt_level,
                                        GetTimeForTesting() + tdr_interval);
  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain3ForTesting()}}, guilt_level,
                                        GetTimeForTesting() + 2 * tdr_interval);

  // Note that querying at given times has side effects, so query in
  // order of increasing time.
  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kAllDomainsBlocked,
            manager->Are3DAPIsBlockedAtTime(
                GetDomain1ForTesting(), JustBeforeExpiration(manager.get())));
  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kAllDomainsBlocked,
            manager->Are3DAPIsBlockedAtTime(
                GetDomain2ForTesting(), JustBeforeExpiration(manager.get())));
  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kAllDomainsBlocked,
            manager->Are3DAPIsBlockedAtTime(
                GetDomain3ForTesting(), JustBeforeExpiration(manager.get())));
  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kNotBlocked,
            manager->Are3DAPIsBlockedAtTime(
                GetDomain1ForTesting(), JustAfterExpiration(manager.get())));
  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kNotBlocked,
            manager->Are3DAPIsBlockedAtTime(
                GetDomain2ForTesting(), JustAfterExpiration(manager.get())));
  EXPECT_EQ(GpuDataManagerImplPrivate::DomainBlockStatus::kNotBlocked,
            manager->Are3DAPIsBlockedAtTime(
                GetDomain3ForTesting(), JustAfterExpiration(manager.get())));
}

TEST_P(GpuDataManagerImplPrivateTestP, MultipleTDRsCanBeUnblocked) {
  ScopedGpuDataManagerImplPrivate manager;
  gpu::DomainGuilt guilt_level = GetParam();

  // TDR = Timeout Detection and Recovery.
  base::TimeDelta tdr_interval = base::Seconds(1);

  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain1ForTesting()}}, guilt_level,
                                        GetTimeForTesting());
  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain2ForTesting()}}, guilt_level,
                                        GetTimeForTesting() + tdr_interval);
  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain3ForTesting()}}, guilt_level,
                                        GetTimeForTesting() + 2 * tdr_interval);
  manager->BlockDomainsFrom3DAPIsAtTime({{GetDomain4ForTesting()}}, guilt_level,
                                        GetTimeForTesting() + 3 * tdr_interval);

  base::Time query_time = JustBeforeExpiration(manager.get());

  EXPECT_EQ(
      GpuDataManagerImplPrivate::DomainBlockStatus::kAllDomainsBlocked,
      manager->Are3DAPIsBlockedAtTime(GetDomain1ForTesting(), query_time));
  EXPECT_EQ(
      GpuDataManagerImplPrivate::DomainBlockStatus::kAllDomainsBlocked,
      manager->Are3DAPIsBlockedAtTime(GetDomain4ForTesting(), query_time));

  manager->UnblockDomainFrom3DAPIs(GetDomain2ForTesting());

  EXPECT_EQ(
      GpuDataManagerImplPrivate::DomainBlockStatus::kAllDomainsBlocked,
      manager->Are3DAPIsBlockedAtTime(GetDomain1ForTesting(), query_time));
  EXPECT_EQ(
      GpuDataManagerImplPrivate::DomainBlockStatus::kAllDomainsBlocked,
      manager->Are3DAPIsBlockedAtTime(GetDomain4ForTesting(), query_time));

  manager->UnblockDomainFrom3DAPIs(GetDomain3ForTesting());

  EXPECT_EQ(
      GpuDataManagerImplPrivate::DomainBlockStatus::kNotBlocked,
      manager->Are3DAPIsBlockedAtTime(GetDomain1ForTesting(), query_time));
  EXPECT_EQ(
      GpuDataManagerImplPrivate::DomainBlockStatus::kNotBlocked,
      manager->Are3DAPIsBlockedAtTime(GetDomain4ForTesting(), query_time));
}

INSTANTIATE_TEST_SUITE_P(GpuDataManagerImplPrivateTest,
                         GpuDataManagerImplPrivateTestP,
                         ::testing::Values(gpu::DomainGuilt::kKnown,
                                           gpu::DomainGuilt::kUnknown));

#if !BUILDFLAG(IS_FUCHSIA)
TEST_F(GpuDataManagerImplPrivateTest, GpuStartsWithGraphiteFeatureFlag) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableSkiaGraphite);

  ScopedGpuDataManagerImplPrivate manager;
  EXPECT_EQ(gpu::GpuMode::HARDWARE_GRAPHITE, manager->GetGpuMode());
}

// On Mac-ARM graphite should fallback to Swiftshader immediately. On other
// platforms graphite should fallback to Ganesh/GL.
TEST_F(GpuDataManagerImplPrivateTest, FallbackFromGraphite) {
  base::test::ScopedFeatureList feature_list;
#if BUILDFLAG(ENABLE_VULKAN)
  feature_list.InitAndDisableFeature(features::kVulkan);
#endif

  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableSkiaGraphite);
#if BUILDFLAG(ENABLE_SWIFTSHADER)
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableUnsafeSwiftShader);
#endif

  ScopedGpuDataManagerImplPrivate manager;
  EXPECT_EQ(gpu::GpuMode::HARDWARE_GRAPHITE, manager->GetGpuMode());

  manager->FallBackToNextGpuMode();
  if (manager->supports_gpu_mode_hardware_gl()) {
    EXPECT_EQ(gpu::GpuMode::HARDWARE_GL, manager->GetGpuMode());
  } else {
    EXPECT_EQ(gpu::GpuMode::SOFTWARE_GL, manager->GetGpuMode());
  }
}
#endif  // !BUILDFLAG(IS_FUCHSIA)

// Tests for UpdateGpuPreferences and UpdateGpuFeatureInfo.
// These run everywhere except Fuchsia, which has different fallback semantics.
#if !BUILDFLAG(IS_FUCHSIA)
// Graphite mode: gr_context_type is kGraphiteDawn and fallback list contains
// kGL for the hardware fallback.
TEST_F(GpuDataManagerImplPrivateTest,
       UpdateGpuPreferences_GraphiteModeFallbackIsGL) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableSkiaGraphite);

  base::test::ScopedFeatureList feature_list;
#if BUILDFLAG(ENABLE_VULKAN)
  feature_list.InitAndDisableFeature(features::kVulkan);
#endif

  ScopedGpuDataManagerImplPrivate manager;
  if (!manager->supports_gpu_mode_hardware_gl()) {
    GTEST_SKIP() << "HARDWARE_GL isn't supported";
  }
  ASSERT_EQ(gpu::GpuMode::HARDWARE_GRAPHITE, manager->GetGpuMode());

  gpu::GpuPreferences prefs;
  manager->UpdateGpuPreferences(&prefs, GPU_PROCESS_KIND_SANDBOXED);

  EXPECT_EQ(gpu::GrContextType::kGraphiteDawn, prefs.gr_context_type);
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)
  ASSERT_EQ(prefs.fallback_gr_context_types.size(), 1u);
  EXPECT_EQ(prefs.fallback_gr_context_types[0], gpu::GrContextType::kGL);
#else
  ASSERT_EQ(prefs.fallback_gr_context_types.size(), 2u);
  EXPECT_EQ(prefs.fallback_gr_context_types[0], gpu::GrContextType::kGL);
  EXPECT_EQ(prefs.fallback_gr_context_types[1], gpu::GrContextType::kNone);
#endif
}

// GL mode: gr_context_type is kGL and there are no hardware fallbacks left.
TEST_F(GpuDataManagerImplPrivateTest,
       UpdateGpuPreferences_GLModeNoHardwareFallback) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableSkiaGraphite);

  base::test::ScopedFeatureList feature_list;
#if BUILDFLAG(ENABLE_VULKAN)
  feature_list.InitAndDisableFeature(features::kVulkan);
#endif

  ScopedGpuDataManagerImplPrivate manager;
  if (!manager->supports_gpu_mode_hardware_gl()) {
    GTEST_SKIP() << "HARDWARE_GL isn't supported";
  }
  ASSERT_EQ(gpu::GpuMode::HARDWARE_GL, manager->GetGpuMode());

  gpu::GpuPreferences prefs;
  manager->UpdateGpuPreferences(&prefs, GPU_PROCESS_KIND_SANDBOXED);

  EXPECT_EQ(gpu::GrContextType::kGL, prefs.gr_context_type);
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)
  EXPECT_TRUE(prefs.fallback_gr_context_types.empty());
#else
  ASSERT_EQ(prefs.fallback_gr_context_types.size(), 1u);
  EXPECT_EQ(prefs.fallback_gr_context_types[0], gpu::GrContextType::kNone);
#endif
}

// After falling back from Graphite to GL, fallback_gr_context_types has no
// hardware types since no hardware modes remain.
TEST_F(GpuDataManagerImplPrivateTest,
       UpdateGpuPreferences_AfterGraphiteFallbackToGL) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableSkiaGraphite);

  base::test::ScopedFeatureList feature_list;
#if BUILDFLAG(ENABLE_VULKAN)
  feature_list.InitAndDisableFeature(features::kVulkan);
#endif

  ScopedGpuDataManagerImplPrivate manager;
  if (!manager->supports_gpu_mode_hardware_gl()) {
    GTEST_SKIP() << "HARDWARE_GL isn't supported";
  }
  ASSERT_EQ(gpu::GpuMode::HARDWARE_GRAPHITE, manager->GetGpuMode());

  manager->FallBackToNextGpuMode();
  ASSERT_EQ(gpu::GpuMode::HARDWARE_GL, manager->GetGpuMode());

  gpu::GpuPreferences prefs;
  manager->UpdateGpuPreferences(&prefs, GPU_PROCESS_KIND_SANDBOXED);

  EXPECT_EQ(gpu::GrContextType::kGL, prefs.gr_context_type);
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)
  EXPECT_TRUE(prefs.fallback_gr_context_types.empty());
#else
  ASSERT_EQ(prefs.fallback_gr_context_types.size(), 1u);
  EXPECT_EQ(prefs.fallback_gr_context_types[0], gpu::GrContextType::kNone);
#endif
}

// Graphite mode with Vulkan also enabled: fallback list contains both kVulkan
// and kGL, with kVulkan tried first (at back()).
TEST_F(GpuDataManagerImplPrivateTest,
       UpdateGpuPreferences_GraphiteModeFallbackIncludesVulkan) {
  if constexpr (!BUILDFLAG(ENABLE_VULKAN)) {
    GTEST_SKIP();
  }
  if (!PlatformSupportsVulkanCompositing()) {
    GTEST_SKIP() << "Platform does not support Vulkan compositing";
  }

  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableSkiaGraphite);

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kVulkan);

  ScopedGpuDataManagerImplPrivate manager;
  if (!manager->supports_gpu_mode_hardware_gl()) {
    GTEST_SKIP() << "HARDWARE_GL isn't supported";
  }
  ASSERT_EQ(gpu::GpuMode::HARDWARE_GRAPHITE, manager->GetGpuMode());

  gpu::GpuPreferences prefs;
  manager->UpdateGpuPreferences(&prefs, GPU_PROCESS_KIND_SANDBOXED);

  EXPECT_EQ(gpu::GrContextType::kGraphiteDawn, prefs.gr_context_type);
  // kVulkan is at front (tried first); kGL is at back.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)
  ASSERT_EQ(prefs.fallback_gr_context_types.size(), 2u);
  EXPECT_EQ(prefs.fallback_gr_context_types[0], gpu::GrContextType::kVulkan);
  EXPECT_EQ(prefs.fallback_gr_context_types[1], gpu::GrContextType::kGL);
#else
  ASSERT_EQ(prefs.fallback_gr_context_types.size(), 3u);
  EXPECT_EQ(prefs.fallback_gr_context_types[0], gpu::GrContextType::kVulkan);
  EXPECT_EQ(prefs.fallback_gr_context_types[1], gpu::GrContextType::kGL);
  EXPECT_EQ(prefs.fallback_gr_context_types[2], gpu::GrContextType::kNone);
#endif
}

// All GPU features are enabled: gpu_mode_ stays HARDWARE_GRAPHITE.
TEST_F(GpuDataManagerImplPrivateTest,
       UpdateGpuFeatureInfo_GraphiteEnabledKeepsGraphiteMode) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableSkiaGraphite);
  ScopedGpuDataManagerImplPrivate manager;
  ASSERT_EQ(gpu::GpuMode::HARDWARE_GRAPHITE, manager->GetGpuMode());

  gpu::GpuFeatureInfo gpu_feature_info;
  for (auto& status : gpu_feature_info.status_values) {
    status = gpu::kGpuFeatureStatusEnabled;
  }

  manager->UpdateGpuFeatureInfo(gpu_feature_info, std::nullopt);
  EXPECT_EQ(gpu::GpuMode::HARDWARE_GRAPHITE, manager->GetGpuMode());
}

// SKIA_GRAPHITE is blocklisted in the feature info: UpdateGpuFeatureInfo's
// loop falls back from HARDWARE_GRAPHITE to HARDWARE_GL.
TEST_F(GpuDataManagerImplPrivateTest,
       UpdateGpuFeatureInfo_GraphiteBlocklistedSwitchesToGL) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableSkiaGraphite);

  base::test::ScopedFeatureList feature_list;
#if BUILDFLAG(ENABLE_VULKAN)
  feature_list.InitAndEnableFeature(features::kVulkan);
#endif

  ScopedGpuDataManagerImplPrivate manager;
  ASSERT_EQ(gpu::GpuMode::HARDWARE_GRAPHITE, manager->GetGpuMode());

  gpu::GpuFeatureInfo gpu_feature_info;
  for (auto& status : gpu_feature_info.status_values) {
    status = gpu::kGpuFeatureStatusEnabled;
  }
  gpu_feature_info.status_values[gpu::GPU_FEATURE_TYPE_SKIA_GRAPHITE] =
      gpu::kGpuFeatureStatusBlocklisted;
  gpu_feature_info.status_values[gpu::GPU_FEATURE_TYPE_VULKAN] =
      gpu::kGpuFeatureStatusDisabled;

  manager->UpdateGpuFeatureInfo(gpu_feature_info, std::nullopt);
  if (manager->supports_gpu_mode_hardware_gl()) {
    EXPECT_EQ(gpu::GpuMode::HARDWARE_GL, manager->GetGpuMode());
  } else {
    EXPECT_EQ(gpu::GpuMode::DISPLAY_COMPOSITOR, manager->GetGpuMode());
  }
}

// No hardware mode is available: the UpdateGpuFeatureInfo loop walks past
// every hardware mode in fallback_modes_ and lands on a non-hardware mode
// (SOFTWARE_GL or DISPLAY_COMPOSITOR depending on which one is present).
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_IOS)
TEST_F(GpuDataManagerImplPrivateTest,
       UpdateGpuFeatureInfo_NoHardwareModeAvailable) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableSkiaGraphite);

  base::test::ScopedFeatureList feature_list;
#if BUILDFLAG(ENABLE_VULKAN)
  feature_list.InitAndEnableFeature(features::kVulkan);
#endif

  ScopedGpuDataManagerImplPrivate manager;
  ASSERT_EQ(gpu::GpuMode::HARDWARE_GRAPHITE, manager->GetGpuMode());

  gpu::GpuFeatureInfo gpu_feature_info;
  for (auto& status : gpu_feature_info.status_values) {
    status = gpu::kGpuFeatureStatusEnabled;
  }
  gpu_feature_info.status_values[gpu::GPU_FEATURE_TYPE_SKIA_GRAPHITE] =
      gpu::kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[gpu::GPU_FEATURE_TYPE_ACCELERATED_GL] =
      gpu::kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[gpu::GPU_FEATURE_TYPE_VULKAN] =
      gpu::kGpuFeatureStatusDisabled;

  manager->UpdateGpuFeatureInfo(gpu_feature_info, std::nullopt);
  const gpu::GpuMode mode = manager->GetGpuMode();
  EXPECT_TRUE(mode == gpu::GpuMode::SOFTWARE_GL ||
              mode == gpu::GpuMode::DISPLAY_COMPOSITOR)
      << "gpu_mode_ = " << static_cast<int>(mode);
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS) &&
        // !BUILDFLAG(IS_IOS)
#endif  // !BUILDFLAG(IS_FUCHSIA)

// Android and Chrome OS do not support software compositing, while Fuchsia does
// not support falling back to software from Vulkan.
// Explicitly disable SkiaGraphite for tests that run with Ganesh as some
// platforms have started shipping Graphite.
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_IOS)
#if !BUILDFLAG(IS_FUCHSIA)
TEST_F(GpuDataManagerImplPrivateTest, NoDefaultFallbackToSwiftShaderForGanesh) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableSkiaGraphite);
  // Ensure --enable-unsafe-swiftshader is not in the command line. It is used
  // by some other tests in this suite.
  command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kEnableUnsafeSwiftShader);

#if BUILDFLAG(IS_WIN)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAllowD3D11WarpFallback);
#endif  // BUILDFLAG(IS_WIN)

  ScopedGpuDataManagerImplPrivate manager;
  if (manager->supports_gpu_mode_hardware_gl()) {
    EXPECT_EQ(gpu::GpuMode::HARDWARE_GL, manager->GetGpuMode());

    manager->FallBackToNextGpuMode();
  }
  EXPECT_EQ(gpu::GpuMode::DISPLAY_COMPOSITOR, manager->GetGpuMode());
}

TEST_F(GpuDataManagerImplPrivateTest, ExplicitFallbackToSwiftShaderForGanesh) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableSkiaGraphite);
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableUnsafeSwiftShader);

  ScopedGpuDataManagerImplPrivate manager;
  if (manager->supports_gpu_mode_hardware_gl()) {
    EXPECT_EQ(gpu::GpuMode::HARDWARE_GL, manager->GetGpuMode());

    // An extra fallback is required if this platform supports Ganesh.
    manager->FallBackToNextGpuMode();
  }
  EXPECT_EQ(gpu::GpuMode::SOFTWARE_GL, manager->GetGpuMode());
}

TEST_F(GpuDataManagerImplPrivateTest,
       FallbackWithSwiftShaderDisabledByFlagsForGanesh) {
  // Make sure that we don't fall back to SwiftShader when it's disabled with
  // --disable-software-rasterizer even if --allow-unsafe-swiftshader is used
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableSkiaGraphite);
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableSoftwareRasterizer);
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableUnsafeSwiftShader);
  ScopedGpuDataManagerImplPrivate manager;
  if (manager->supports_gpu_mode_hardware_gl()) {
    EXPECT_EQ(gpu::GpuMode::HARDWARE_GL, manager->GetGpuMode());

    // An extra fallback is required if this platform supports Ganesh.
    manager->FallBackToNextGpuMode();
  }
  gpu::GpuMode expected_mode = gpu::GpuMode::DISPLAY_COMPOSITOR;
  EXPECT_EQ(expected_mode, manager->GetGpuMode());
}

TEST_F(GpuDataManagerImplPrivateTest,
       FallbackFromGraphiteWithSwiftShaderDisabled) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableSkiaGraphite);
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableSoftwareRasterizer);

  ScopedGpuDataManagerImplPrivate manager;
  EXPECT_EQ(gpu::GpuMode::HARDWARE_GRAPHITE, manager->GetGpuMode());

  if (manager->supports_gpu_mode_hardware_gl()) {
    // An extra fallback is required if this platform supports Ganesh.
    manager->FallBackToNextGpuMode();
  }
  manager->FallBackToNextGpuMode();

  gpu::GpuMode expected_mode = gpu::GpuMode::DISPLAY_COMPOSITOR;
  EXPECT_EQ(expected_mode, manager->GetGpuMode());
}
#endif  // !BUILDFLAG(IS_FUCHSIA)

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
TEST_F(GpuDataManagerImplPrivateTest,
       ExplicitFallbackToSwiftShaderForGraphite) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableSkiaGraphite);
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableUnsafeSwiftShader);

  ScopedGpuDataManagerImplPrivate manager;
  EXPECT_EQ(gpu::GpuMode::HARDWARE_GRAPHITE, manager->GetGpuMode());

  if (manager->supports_gpu_mode_hardware_gl()) {
    // An extra fallback is required if this platform supports Ganesh.
    manager->FallBackToNextGpuMode();
  }
  manager->FallBackToNextGpuMode();

  EXPECT_EQ(gpu::GpuMode::SOFTWARE_GL, manager->GetGpuMode());
}

TEST_F(GpuDataManagerImplPrivateTest,
       FallbackWithSwiftShaderDisabledByFlagsForGraphite) {
  // Make sure that we don't fall back to SwiftShader when it's disabled with
  // --disable-software-rasterizer even if --allow-unsafe-swiftshader is used
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableSkiaGraphite);
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableSoftwareRasterizer);
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableUnsafeSwiftShader);
  ScopedGpuDataManagerImplPrivate manager;
  EXPECT_EQ(gpu::GpuMode::HARDWARE_GRAPHITE, manager->GetGpuMode());

  manager->FallBackToNextGpuMode();

  if (manager->supports_gpu_mode_hardware_gl()) {
    // An extra fallback is required if this platform supports Ganesh.
    manager->FallBackToNextGpuMode();
  }

  gpu::GpuMode expected_mode = gpu::GpuMode::DISPLAY_COMPOSITOR;
  EXPECT_EQ(expected_mode, manager->GetGpuMode());
}
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

#if !BUILDFLAG(IS_FUCHSIA)
TEST_F(GpuDataManagerImplPrivateTest, GpuStartsWithGpuDisabled) {
#if BUILDFLAG(IS_WIN)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAllowD3D11WarpFallback);
#endif  // BUILDFLAG(IS_WIN)

  // Ensure --enable-unsafe-swiftshader is not in the command line. It is used
  // by some other tests in this suite.
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(switches::kDisableGpu);
  command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kEnableUnsafeSwiftShader);

  ScopedGpuDataManagerImplPrivate manager;
  EXPECT_EQ(gpu::GpuMode::DISPLAY_COMPOSITOR, manager->GetGpuMode());
  EXPECT_FALSE(manager->HardwareAccelerationEnabled());
  EXPECT_TRUE(manager->IsGpuCompositingDisabled());
}
#endif  // !BUILDFLAG(IS_FUCHSIA)
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS) &&
        // !BUILDFLAG(IS_IOS)

#if BUILDFLAG(ENABLE_VULKAN)
TEST_F(GpuDataManagerImplPrivateTest, GpuStartsWithVulkanFeatureFlag) {
  if (!PlatformSupportsVulkanCompositing()) {
    GTEST_SKIP() << "Platform does not support Vulkan compositing";
  }
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableSkiaGraphite);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kVulkan);
  ScopedGpuDataManagerImplPrivate manager;
  EXPECT_EQ(gpu::GpuMode::HARDWARE_VULKAN, manager->GetGpuMode());
}

// Don't run these tests on Fuchsia, which doesn't support falling back from
// Vulkan.
#if !BUILDFLAG(IS_FUCHSIA)
TEST_F(GpuDataManagerImplPrivateTest, FallbackFromVulkanToGL) {
  if (!PlatformSupportsVulkanCompositing()) {
    GTEST_SKIP() << "Platform does not support Vulkan compositing";
  }
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableSkiaGraphite);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kVulkan);
  ScopedGpuDataManagerImplPrivate manager;
  EXPECT_EQ(gpu::GpuMode::HARDWARE_VULKAN, manager->GetGpuMode());

  manager->FallBackToNextGpuMode();
  EXPECT_EQ(gpu::GpuMode::HARDWARE_GL, manager->GetGpuMode());
}

TEST_F(GpuDataManagerImplPrivateTest, VulkanInitializationFails) {
  if (!PlatformSupportsVulkanCompositing()) {
    GTEST_SKIP() << "Platform does not support Vulkan compositing";
  }
  // Ensure --enable-unsafe-swiftshader is not in the command line. It is used
  // by some other tests in this suite.
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kEnableUnsafeSwiftShader);
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableSkiaGraphite);

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kVulkan},
                                {
#if BUILDFLAG(IS_WIN)
                                    features::kAllowD3D11WarpFallback,
#endif  // BUILDFLAG(IS_WIN)
                                });

  ScopedGpuDataManagerImplPrivate manager;
  EXPECT_EQ(gpu::GpuMode::HARDWARE_VULKAN, manager->GetGpuMode());

  // Simulate GPU process initialization completing with Vulkan unavailable.
  gpu::GpuFeatureInfo gpu_feature_info = GetGpuFeatureInfoWithOneDisabled(
      gpu::GpuFeatureType::GPU_FEATURE_TYPE_VULKAN);
  manager->UpdateGpuFeatureInfo(gpu_feature_info, std::nullopt);

  // GpuDataManager should update its mode to be GL.
  EXPECT_EQ(gpu::GpuMode::HARDWARE_GL, manager->GetGpuMode());

  // The first fallback should go to the display compositor on platforms where
  // fallback to software is allowed.
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_IOS)
  manager->FallBackToNextGpuMode();
  EXPECT_EQ(gpu::GpuMode::DISPLAY_COMPOSITOR, manager->GetGpuMode());
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS) &&
        // !BUILDFLAG(IS_IOS)
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_IOS)
TEST_F(GpuDataManagerImplPrivateTest, FallbackFromVulkanWithGLDisabled) {
  if (!PlatformSupportsVulkanCompositing()) {
    GTEST_SKIP() << "Platform does not support Vulkan compositing";
  }
  // Ensure --enable-unsafe-swiftshader is not in the command line. It is used
  // by some other tests in this suite.
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kEnableUnsafeSwiftShader);
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableSkiaGraphite);

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kVulkan},
                                {
#if BUILDFLAG(IS_WIN)
                                    features::kAllowD3D11WarpFallback,
#endif  // BUILDFLAG(IS_WIN)
                                });
  ScopedGpuDataManagerImplPrivate manager;
  EXPECT_EQ(gpu::GpuMode::HARDWARE_VULKAN, manager->GetGpuMode());

  // Simulate GPU process initialization completing with GL unavailable.
  gpu::GpuFeatureInfo gpu_feature_info = GetGpuFeatureInfoWithOneDisabled(
      gpu::GpuFeatureType::GPU_FEATURE_TYPE_ACCELERATED_GL);
  manager->UpdateGpuFeatureInfo(gpu_feature_info, std::nullopt);

  manager->FallBackToNextGpuMode();
  EXPECT_EQ(gpu::GpuMode::DISPLAY_COMPOSITOR, manager->GetGpuMode());
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS) &&
        // !BUILDFLAG(IS_IOS)
#endif  // !BUILDFLAG(IS_FUCHSIA)

#if BUILDFLAG(IS_OZONE)
TEST_F(GpuDataManagerImplPrivateTest, VulkanCompositingDisabledOnWayland) {
  if (!ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Requires Ozone/Wayland";
  }

  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableSkiaGraphite);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kVulkan);

  ScopedGpuDataManagerImplPrivate manager;
  EXPECT_EQ(gpu::GpuMode::HARDWARE_GL, manager->GetGpuMode());

  gpu::GpuPreferences prefs;
  manager->UpdateGpuPreferences(&prefs, GPU_PROCESS_KIND_SANDBOXED);
  EXPECT_EQ(gpu::GrContextType::kGL, prefs.gr_context_type);
  EXPECT_EQ(gpu::VulkanImplementationName::kNone, prefs.use_vulkan);
}

TEST_F(GpuDataManagerImplPrivateTest,
       UpdateGpuPreferences_GraphiteModeFallbackSkipsVulkanOnWayland) {
  if (!ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Requires Ozone/Wayland";
  }

  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableSkiaGraphite);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kVulkan);

  ScopedGpuDataManagerImplPrivate manager;
  ASSERT_EQ(gpu::GpuMode::HARDWARE_GRAPHITE, manager->GetGpuMode());

  gpu::GpuPreferences prefs;
  prefs.use_vulkan = gpu::VulkanImplementationName::kForcedNative;
  manager->UpdateGpuPreferences(&prefs, GPU_PROCESS_KIND_SANDBOXED);
  EXPECT_EQ(gpu::GrContextType::kGraphiteDawn, prefs.gr_context_type);
  EXPECT_EQ(gpu::VulkanImplementationName::kNone, prefs.use_vulkan);
  EXPECT_FALSE(std::ranges::contains(prefs.fallback_gr_context_types,
                                     gpu::GrContextType::kVulkan));
}
#endif  // BUILDFLAG(IS_OZONE)
#endif  // BUILDFLAG(ENABLE_VULKAN)

TEST_F(GpuDataManagerImplPrivateTest,
       RunWhenGpuFeatureInfoAvailable_WaitsUntilUpdate) {
  ScopedGpuDataManagerImpl manager;

  std::optional<gpu::GpuFeatureInfo> received;
  base::RunLoop run_loop;
  manager->RunWhenGpuFeatureInfoAvailable(base::BindOnce(
      [](std::optional<gpu::GpuFeatureInfo>* out, base::OnceClosure quit,
         const gpu::GpuFeatureInfo& info) {
        *out = info;
        std::move(quit).Run();
      },
      &received, run_loop.QuitClosure()));

  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(received.has_value());

  gpu::GpuFeatureInfo feature_info;
  for (auto& status : feature_info.status_values) {
    status = gpu::kGpuFeatureStatusEnabled;
  }
  feature_info.enabled_gpu_driver_bug_workarounds.push_back(42);
  manager->UpdateGpuFeatureInfo(feature_info, std::nullopt);

  run_loop.Run();
  ASSERT_TRUE(received.has_value());
  EXPECT_EQ(received->enabled_gpu_driver_bug_workarounds,
            std::vector<int32_t>{42});
}

TEST_F(GpuDataManagerImplPrivateTest,
       RunWhenGpuFeatureInfoAvailable_AlreadyAvailablePostsAsync) {
  ScopedGpuDataManagerImpl manager;

  gpu::GpuFeatureInfo feature_info;
  for (auto& status : feature_info.status_values) {
    status = gpu::kGpuFeatureStatusEnabled;
  }
  feature_info.enabled_gpu_driver_bug_workarounds.push_back(7);
  manager->UpdateGpuFeatureInfo(feature_info, std::nullopt);

  bool called = false;
  std::optional<gpu::GpuFeatureInfo> received;
  base::RunLoop run_loop;
  manager->RunWhenGpuFeatureInfoAvailable(base::BindOnce(
      [](bool* called_out, std::optional<gpu::GpuFeatureInfo>* out,
         base::OnceClosure quit, const gpu::GpuFeatureInfo& info) {
        *called_out = true;
        *out = info;
        std::move(quit).Run();
      },
      &called, &received, run_loop.QuitClosure()));

  // Must be posted asynchronously, not invoked synchronously under lock.
  EXPECT_FALSE(called);

  run_loop.Run();
  EXPECT_TRUE(called);
  ASSERT_TRUE(received.has_value());
  EXPECT_EQ(received->enabled_gpu_driver_bug_workarounds,
            std::vector<int32_t>{7});
}

TEST_F(GpuDataManagerImplPrivateTest,
       RunWhenGpuFeatureInfoAvailable_MultipleWaiters) {
  ScopedGpuDataManagerImpl manager;

  int call_count = 0;
  base::RunLoop run_loop;
  auto make_cb = [&]() {
    return base::BindOnce(
        [](int* count, base::RepeatingClosure quit,
           const gpu::GpuFeatureInfo&) {
          ++(*count);
          if (*count == 2) {
            quit.Run();
          }
        },
        &call_count, run_loop.QuitClosure());
  };

  manager->RunWhenGpuFeatureInfoAvailable(make_cb());
  manager->RunWhenGpuFeatureInfoAvailable(make_cb());

  gpu::GpuFeatureInfo feature_info;
  for (auto& status : feature_info.status_values) {
    status = gpu::kGpuFeatureStatusEnabled;
  }
  manager->UpdateGpuFeatureInfo(feature_info, std::nullopt);

  run_loop.Run();
  EXPECT_EQ(call_count, 2);
}

TEST_F(GpuDataManagerImplPrivateTest,
       RunWhenGpuFeatureInfoAvailable_WaitsAfterFallBackToNextGpuMode) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableUnsafeSwiftShader);
  ScopedGpuDataManagerImpl manager;
  if (manager->GetGpuMode() == gpu::GpuMode::DISPLAY_COMPOSITOR ||
      !manager->CanFallback()) {
    GTEST_SKIP() << "Requires at least one GPU mode fallback before "
                    "DISPLAY_COMPOSITOR";
  }

  gpu::GpuFeatureInfo initial_info;
  for (auto& status : initial_info.status_values) {
    status = gpu::kGpuFeatureStatusEnabled;
  }
  initial_info.enabled_gpu_driver_bug_workarounds.push_back(1);
  manager->UpdateGpuFeatureInfo(initial_info, std::nullopt);

  // Mode fallback invalidates current GPU process feature info (unless falling
  // back directly to DISPLAY_COMPOSITOR, which immediately calls
  // OnGpuBlocked()).
  manager->FallBackToNextGpuMode();
  if (manager->GetGpuMode() == gpu::GpuMode::DISPLAY_COMPOSITOR) {
    GTEST_SKIP() << "Fell back directly to DISPLAY_COMPOSITOR";
  }

  std::optional<gpu::GpuFeatureInfo> received;
  base::RunLoop run_loop;
  manager->RunWhenGpuFeatureInfoAvailable(base::BindOnce(
      [](std::optional<gpu::GpuFeatureInfo>* out, base::OnceClosure quit,
         const gpu::GpuFeatureInfo& info) {
        *out = info;
        std::move(quit).Run();
      },
      &received, run_loop.QuitClosure()));

  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(received.has_value());

  gpu::GpuFeatureInfo restarted_info;
  for (auto& status : restarted_info.status_values) {
    status = gpu::kGpuFeatureStatusEnabled;
  }
  restarted_info.enabled_gpu_driver_bug_workarounds.push_back(99);
  manager->UpdateGpuFeatureInfo(restarted_info, std::nullopt);

  run_loop.Run();
  ASSERT_TRUE(received.has_value());
  EXPECT_EQ(received->enabled_gpu_driver_bug_workarounds,
            std::vector<int32_t>{99});
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_IOS) && \
    !BUILDFLAG(IS_FUCHSIA)
TEST_F(
    GpuDataManagerImplPrivateTest,
    RunWhenGpuFeatureInfoAvailable_ResolvesWithoutWaitingWhenGpuAccessDisallowed) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(switches::kDisableGpu);
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableSoftwareRasterizer);

  ScopedGpuDataManagerImpl manager;
  ASSERT_FALSE(manager->GpuAccessAllowed(nullptr));

  std::optional<gpu::GpuFeatureInfo> received;
  base::RunLoop run_loop;
  manager->RunWhenGpuFeatureInfoAvailable(base::BindOnce(
      [](std::optional<gpu::GpuFeatureInfo>* out, base::OnceClosure quit,
         const gpu::GpuFeatureInfo& info) {
        *out = info;
        std::move(quit).Run();
      },
      &received, run_loop.QuitClosure()));

  run_loop.Run();
  ASSERT_TRUE(received.has_value());
  EXPECT_TRUE(received->IsInitialized());
}

TEST_F(
    GpuDataManagerImplPrivateTest,
    RunWhenGpuFeatureInfoAvailable_FlushesQueuedCallbacksOnFallbackToDisplayCompositor) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableSoftwareRasterizer);

  ScopedGpuDataManagerImpl manager;
  ASSERT_TRUE(manager->GpuAccessAllowed(nullptr));

  std::optional<gpu::GpuFeatureInfo> received;
  base::RunLoop run_loop;
  manager->RunWhenGpuFeatureInfoAvailable(base::BindOnce(
      [](std::optional<gpu::GpuFeatureInfo>* out, base::OnceClosure quit,
         const gpu::GpuFeatureInfo& info) {
        *out = info;
        std::move(quit).Run();
      },
      &received, run_loop.QuitClosure()));

  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(received.has_value());

  while (manager->GetGpuMode() != gpu::GpuMode::DISPLAY_COMPOSITOR) {
    manager->FallBackToNextGpuMode();
  }

  run_loop.Run();
  ASSERT_TRUE(received.has_value());
  EXPECT_TRUE(received->IsInitialized());
  EXPECT_EQ(received->status_values[gpu::GPU_FEATURE_TYPE_ACCELERATED_GL],
            gpu::kGpuFeatureStatusDisabled);
}

TEST_F(
    GpuDataManagerImplPrivateTest,
    RunWhenGpuFeatureInfoAvailable_FlushesQueuedCallbacksOnDisableHardwareAcceleration) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableSoftwareRasterizer);

  ScopedGpuDataManagerImpl manager;
  ASSERT_TRUE(manager->HardwareAccelerationEnabled());

  std::optional<gpu::GpuFeatureInfo> received;
  base::RunLoop run_loop;
  manager->RunWhenGpuFeatureInfoAvailable(base::BindOnce(
      [](std::optional<gpu::GpuFeatureInfo>* out, base::OnceClosure quit,
         const gpu::GpuFeatureInfo& info) {
        *out = info;
        std::move(quit).Run();
      },
      &received, run_loop.QuitClosure()));

  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(received.has_value());

  manager->DisableHardwareAcceleration();
  ASSERT_EQ(manager->GetGpuMode(), gpu::GpuMode::DISPLAY_COMPOSITOR);

  run_loop.Run();
  ASSERT_TRUE(received.has_value());
  EXPECT_TRUE(received->IsInitialized());
  EXPECT_EQ(received->status_values[gpu::GPU_FEATURE_TYPE_ACCELERATED_GL],
            gpu::kGpuFeatureStatusDisabled);
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS) &&
        // !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_FUCHSIA)

}  // namespace content
