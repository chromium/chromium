// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_AUDIO_TEST_MOCK_LOOPBACK_SOURCE_H_
#define SERVICES_AUDIO_TEST_MOCK_LOOPBACK_SOURCE_H_

#include "media/base/audio_parameters.h"
#include "services/audio/loopback_source.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace audio {

class MockLoopbackSource : public LoopbackSource {
 public:
  MockLoopbackSource();
  ~MockLoopbackSource() override;

  MockLoopbackSource(const MockLoopbackSource&) = delete;
  MockLoopbackSource& operator=(const MockLoopbackSource&) = delete;

  MOCK_METHOD(const media::AudioParameters&,
              GetAudioParameters,
              (),
              (const, override));
  MOCK_METHOD(void, StartSnooping, (Snooper * snooper), (override));
  MOCK_METHOD(void, StopSnooping, (Snooper * snooper), (override));
  MOCK_METHOD(void, StartMuting, (), (override));
  MOCK_METHOD(void, StopMuting, (), (override));
  MOCK_METHOD(bool, IsMuting, ());
};

}  // namespace audio

#endif  // SERVICES_AUDIO_TEST_MOCK_LOOPBACK_SOURCE_H_
