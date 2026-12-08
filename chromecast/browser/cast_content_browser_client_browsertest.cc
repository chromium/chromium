// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromecast/browser/cast_content_browser_client.h"

#include "base/command_line.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "build/build_config.h"
#include "chromecast/base/chromecast_switches.h"
#include "chromecast/browser/cast_browser_process.h"
#include "chromecast/browser/test/cast_browser_test.h"
#include "content/public/test/browser_test.h"
#include "media/audio/audio_device_description.h"
#include "media/audio/audio_io.h"
#include "media/audio/audio_manager.h"
#include "media/base/audio_parameters.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace chromecast::shell {
namespace {

#if BUILDFLAG(IS_LINUX)
using CastContentBrowserClientAudioBrowserTest = CastBrowserTest;

IN_PROC_BROWSER_TEST_F(CastContentBrowserClientAudioBrowserTest,
                       UsesCastAudioManagerByDefault) {
  ::media::AudioManager* audio_manager = ::media::AudioManager::Get();
  ASSERT_NE(audio_manager, nullptr);
  EXPECT_EQ(audio_manager->GetName(), "Cast");
}

class CastContentBrowserClientPlatformAudioBrowserTest
    : public CastBrowserTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    CastBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kDisableMojoRenderer);
  }
};

IN_PROC_BROWSER_TEST_F(CastContentBrowserClientPlatformAudioBrowserTest,
                       UsesPlatformAudioManagerWhenMojoRendererDisabled) {
  ::media::AudioManager* audio_manager = ::media::AudioManager::Get();
  ASSERT_NE(audio_manager, nullptr);
  EXPECT_NE(audio_manager->GetName(), "Cast");
  EXPECT_NE(CastBrowserProcess::GetInstance()
                ->browser_client()
                ->media_resource_tracker(),
            nullptr);

  base::RunLoop run_loop;
  audio_manager->GetTaskRunner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        ::media::AudioParameters params(
            ::media::AudioParameters::AUDIO_PCM_LOW_LATENCY,
            ::media::ChannelLayoutConfig::Stereo(), 48000, 480);
        ::media::AudioOutputStream* stream =
            audio_manager->MakeAudioOutputStreamProxy(
                params, ::media::AudioDeviceDescription::kDefaultDeviceId);
        EXPECT_NE(stream, nullptr);
        if (stream) {
          EXPECT_TRUE(stream->Open());
          stream->Close();
        }
        run_loop.Quit();
      }));
  run_loop.Run();
}
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace
}  // namespace chromecast::shell
