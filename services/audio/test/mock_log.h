// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_AUDIO_TEST_MOCK_LOG_H_
#define SERVICES_AUDIO_TEST_MOCK_LOG_H_

#include <string>

#include "base/functional/bind.h"
#include "media/base/audio_parameters.h"
#include "media/mojo/mojom/audio_logging.mojom.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace audio {

class MockLog : public media::mojom::AudioLog {
 public:
  MockLog();

  MockLog(const MockLog&) = delete;
  MockLog& operator=(const MockLog&) = delete;

  ~MockLog() override;

  // Should only be called once.
  mojo::PendingRemote<media::mojom::AudioLog> MakeRemote() {
    mojo::PendingRemote<media::mojom::AudioLog> remote;
    receiver_.Bind(remote.InitWithNewPipeAndPassReceiver());
    receiver_.set_disconnect_handler(base::BindOnce(
        &MockLog::BindingConnectionError, base::Unretained(this)));
    return remote;
  }

  MOCK_METHOD(void,
              OnCreated,
              (const media::AudioParameters& params,
               const std::string& device_id),
              (override));
  MOCK_METHOD(void, OnStarted, (), (override));
  MOCK_METHOD(void, OnStopped, (), (override));
  MOCK_METHOD(void, OnClosed, (), (override));
  MOCK_METHOD(void, OnError, (), (override));
  MOCK_METHOD(void, OnSetVolume, (double), (override));
  MOCK_METHOD(void, OnProcessingStateChanged, (const std::string&), (override));
  MOCK_METHOD(void, OnLogMessage, (const std::string&), (override));

  MOCK_METHOD(void, BindingConnectionError, ());

 private:
  mojo::Receiver<media::mojom::AudioLog> receiver_;
};

}  // namespace audio

#endif  // SERVICES_AUDIO_TEST_MOCK_LOG_H_
