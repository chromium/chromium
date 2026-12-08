// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/video_texture_publisher/video_texture_publisher.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/command_line.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "components/video_texture_publisher/switches.h"
#include "components/video_texture_publisher/video_texture_publisher_config.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "media/capture/mojom/video_capture_buffer.mojom.h"
#include "media/capture/mojom/video_capture_types.mojom.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/switches.h"

namespace video_texture_publisher {

TEST(VideoTexturePublisherConfigTest, ReturnsNulloptWithoutSwitch) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  EXPECT_EQ(std::nullopt,
            VideoTexturePublisherConfig::CreateFromCommandLine(command_line));
}

TEST(VideoTexturePublisherConfigTest, ParsesSwitchAndClampsFps) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  command_line.AppendSwitchASCII(switches::kVideoTextureShareName,
                                 "TestChannel");
  command_line.AppendSwitchASCII(switches::kVideoTextureShareFps, "500");

  std::optional<VideoTexturePublisherConfig> config =
      VideoTexturePublisherConfig::CreateFromCommandLine(command_line);
  ASSERT_TRUE(config.has_value());
  EXPECT_EQ("TestChannel", config->sender_name());
  EXPECT_EQ(VideoTexturePublisherConfig::kMaxTargetFps, config->target_fps());

  base::CommandLine default_fps_line(base::CommandLine::NO_PROGRAM);
  default_fps_line.AppendSwitchASCII(switches::kVideoTextureShareName,
                                     "DefaultFpsChannel");
  default_fps_line.AppendSwitchASCII(switches::kVideoTextureShareFps, "0");

  std::optional<VideoTexturePublisherConfig> default_config =
      VideoTexturePublisherConfig::CreateFromCommandLine(default_fps_line);
  ASSERT_TRUE(default_config.has_value());
  EXPECT_EQ(VideoTexturePublisherConfig::kDefaultTargetFps,
            default_config->target_fps());
}

TEST(VideoTexturePublisherConfigTest,
     SanitizesUntrustedCharactersInSenderName) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  command_line.AppendSwitchASCII(switches::kVideoTextureShareName,
                                 "../../Stage Main\\Feed:01");

  std::optional<VideoTexturePublisherConfig> config =
      VideoTexturePublisherConfig::CreateFromCommandLine(command_line);
  ASSERT_TRUE(config.has_value());
  EXPECT_EQ("Stage_MainFeed01", config->sender_name());

  EXPECT_EQ(std::nullopt, VideoTexturePublisherConfig::Create("../.."));
}

class VideoTexturePublisherTest : public content::RenderViewHostTestHarness {
 protected:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    VideoTexturePublisher::ResetClaimedSwitchForTesting();
  }
};

TEST_F(VideoTexturePublisherTest, DisabledByDefaultWithoutSwitch) {
  EXPECT_EQ(nullptr, VideoTexturePublisher::MaybeCreate(*web_contents()));
}

TEST_F(VideoTexturePublisherTest, DisabledWhenFeatureKillSwitchIsOff) {
  base::test::ScopedCommandLine scoped_command_line;
  base::CommandLine* command_line = scoped_command_line.GetProcessCommandLine();
  command_line->AppendSwitchASCII(switches::kVideoTextureShareName,
                                  "BlockedByKillSwitch");

  std::optional<VideoTexturePublisherConfig> explicit_config =
      VideoTexturePublisherConfig::Create("ExplicitBlockedChannel");
  ASSERT_TRUE(explicit_config.has_value());

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(features::kVideoTexturePublisher);

    EXPECT_EQ(nullptr, VideoTexturePublisher::MaybeCreate(*web_contents()));
    EXPECT_EQ(nullptr, VideoTexturePublisher::MaybeCreate(*web_contents(),
                                                          *explicit_config));
  }

  // Confirm the disabled kill-switch did not consume the CLI claim.
  EXPECT_NE(nullptr, VideoTexturePublisher::MaybeCreate(*web_contents()));
}

TEST_F(VideoTexturePublisherTest, CliSwitchClaimsOnlyFirstWebContents) {
  base::test::ScopedCommandLine scoped_command_line;
  base::CommandLine* command_line = scoped_command_line.GetProcessCommandLine();
  command_line->AppendSwitchASCII(switches::kVideoTextureShareName,
                                  "SingleClaimChannel");

  std::unique_ptr<VideoTexturePublisher> publisher1 =
      VideoTexturePublisher::MaybeCreate(*web_contents());
  ASSERT_NE(nullptr, publisher1);

  std::unique_ptr<content::WebContents> second_contents =
      CreateTestWebContents();
  EXPECT_EQ(nullptr, VideoTexturePublisher::MaybeCreate(*second_contents));
}

TEST_F(VideoTexturePublisherTest,
       MaybeCreateAndObserveWebContentsRebindsOnDiscard) {
  base::test::ScopedCommandLine scoped_command_line;
  base::CommandLine* command_line = scoped_command_line.GetProcessCommandLine();
  command_line->AppendSwitchASCII(switches::kVideoTextureShareName,
                                  "TabFeaturesChannel");

  std::unique_ptr<VideoTexturePublisher> tab_publisher =
      VideoTexturePublisher::MaybeCreate(*web_contents());
  ASSERT_NE(nullptr, tab_publisher);
  EXPECT_EQ(web_contents(), tab_publisher->web_contents());

  std::unique_ptr<content::WebContents> replacement_contents =
      CreateTestWebContents();
  tab_publisher->ObserveWebContents(*replacement_contents);
  EXPECT_EQ(replacement_contents.get(), tab_publisher->web_contents());
}

TEST_F(VideoTexturePublisherTest,
       BlocksInteractiveOffTheRecordContextsUnlessHeadless) {
  base::test::ScopedCommandLine scoped_command_line;
  base::CommandLine* command_line = scoped_command_line.GetProcessCommandLine();
  command_line->RemoveSwitch(::switches::kHeadless);

  content::TestBrowserContext* harness_context =
      content::TestBrowserContext::FromBrowserContext(browser_context());
  EXPECT_TRUE(
      VideoTexturePublisher::IsAllowedForBrowserContext(*harness_context));

  std::optional<VideoTexturePublisherConfig> blocked_config =
      VideoTexturePublisherConfig::Create("BlockedOtrChannel");
  ASSERT_TRUE(blocked_config.has_value());

  harness_context->set_is_off_the_record(true);
  std::unique_ptr<content::WebContents> otr_contents = CreateTestWebContents();
  EXPECT_FALSE(
      VideoTexturePublisher::IsAllowedForBrowserContext(*harness_context));
  EXPECT_EQ(nullptr,
            VideoTexturePublisher::MaybeCreate(*otr_contents, *blocked_config));

  command_line->AppendSwitch(::switches::kHeadless);
  EXPECT_TRUE(
      VideoTexturePublisher::IsAllowedForBrowserContext(*harness_context));
  std::optional<VideoTexturePublisherConfig> headless_config =
      VideoTexturePublisherConfig::Create("HeadlessOtrChannel");
  ASSERT_TRUE(headless_config.has_value());
  std::unique_ptr<VideoTexturePublisher> headless_otr_publisher =
      VideoTexturePublisher::MaybeCreate(*otr_contents,
                                         std::move(*headless_config));
  EXPECT_NE(nullptr, headless_otr_publisher);

  headless_otr_publisher.reset();
  otr_contents.reset();
  harness_context->set_is_off_the_record(false);
}

TEST_F(VideoTexturePublisherTest, IgnoresFramesWithEmptyContentRect) {
  std::optional<VideoTexturePublisherConfig> config =
      VideoTexturePublisherConfig::Create("EmptyRectChannel");
  ASSERT_TRUE(config.has_value());
  std::unique_ptr<VideoTexturePublisher> publisher =
      VideoTexturePublisher::MaybeCreate(*web_contents(), std::move(*config));
  ASSERT_NE(nullptr, publisher);
  viz::mojom::FrameSinkVideoConsumer* consumer = publisher.get();

  auto empty_rect_info = media::mojom::VideoFrameInfo::New();
  empty_rect_info->coded_size = gfx::Size(64, 64);
  consumer->OnFrameCaptured(
      media::mojom::VideoBufferHandle::NewGpuMemoryBufferHandle(
          gfx::GpuMemoryBufferHandle()),
      std::move(empty_rect_info), /*content_rect=*/gfx::Rect(),
      mojo::NullRemote());
  EXPECT_EQ(0u, publisher->frame_counter_for_testing());

  auto valid_rect_info = media::mojom::VideoFrameInfo::New();
  valid_rect_info->coded_size = gfx::Size(64, 64);
  consumer->OnFrameCaptured(
      media::mojom::VideoBufferHandle::NewGpuMemoryBufferHandle(
          gfx::GpuMemoryBufferHandle()),
      std::move(valid_rect_info), /*content_rect=*/gfx::Rect(64, 64),
      mojo::NullRemote());
  EXPECT_EQ(1u, publisher->frame_counter_for_testing());
}

TEST_F(VideoTexturePublisherTest,
       HandlesNonGpuBufferFramesWithoutIncrementingCounter) {
  std::optional<VideoTexturePublisherConfig> config =
      VideoTexturePublisherConfig::Create("ShmemChannel");
  ASSERT_TRUE(config.has_value());
  std::unique_ptr<VideoTexturePublisher> publisher =
      VideoTexturePublisher::MaybeCreate(*web_contents(), std::move(*config));
  ASSERT_NE(nullptr, publisher);
  viz::mojom::FrameSinkVideoConsumer* consumer = publisher.get();

  for (int i = 0; i < 3; ++i) {
    auto mapped_region = base::ReadOnlySharedMemoryRegion::Create(256);
    ASSERT_TRUE(mapped_region.IsValid());
    auto info = media::mojom::VideoFrameInfo::New();
    info->coded_size = gfx::Size(8, 8);
    consumer->OnFrameCaptured(
        media::mojom::VideoBufferHandle::NewReadOnlyShmemRegion(
            std::move(mapped_region.region)),
        std::move(info), /*content_rect=*/gfx::Rect(8, 8), mojo::NullRemote());
  }
  EXPECT_EQ(0u, publisher->frame_counter_for_testing());
}

}  // namespace video_texture_publisher
