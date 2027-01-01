// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TTC_APP_TTC_BACKEND_H_
#define COMPONENTS_TTC_APP_TTC_BACKEND_H_

#include <stdint.h>

#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/ttc/app/public/error_codes.h"
#include "components/ttc/app/public/page_context_types.h"
#include "components/ttc/app/public/tool_types.h"
#include "components/ttc/app/public/turn_state_update.h"

namespace ttc {

class Conversation;
struct ServerJournalEvent;

// Generic interface for communicating with a TTC model backend.
class TtcBackend {
 public:
  class Observer {
   public:
    virtual ~Observer() = default;

    // Called when the backend has set up the application and the session is
    // ready to be interacted with.
    virtual void OnBackendInitialized() = 0;

    // Called when the application on the backend has shut down. The session
    // can no longer be interacted with.
    virtual void OnBackendClosed() = 0;

    // Called when the application on the backend failed with `error`. The
    // session can no longer be interacted with.
    virtual void OnBackendError(ErrorCode error) = 0;

    virtual void OnTranscriptions(const std::string& input_transcription,
                                  const std::string& output_transcription) = 0;
    // `audio_data` holds signed 16-bit PCM samples. The buffer is only valid
    // for the duration of the call; implementations that retain the audio must
    // copy it.
    virtual void OnAudioOutput(base::span<const int16_t> audio_data,
                               int64_t sequence_number) = 0;
    virtual void OnGenerationStateChanged(bool started,
                                          bool completed,
                                          bool interrupted) = 0;
    virtual void OnModelTurnStateUpdate(ModelTurnStateUpdate update,
                                        int64_t generation_id) = 0;
    virtual void OnUserTurnStateUpdate(UserTurnStateUpdate update) = 0;
    // Called with tool calls that the backend sent together. `tool_calls` is
    // never empty.
    virtual void OnToolCallBatch(std::vector<PendingToolCall> tool_calls) = 0;
    virtual void OnJournalEvent(const ServerJournalEvent& journal_event) = 0;
  };

  virtual ~TtcBackend() = default;

  // Binds the owning `conversation` to this backend after construction.
  virtual void BindConversation(Conversation& conversation) {}

  // Starts the streaming session with the backend, declaring `complete_toolset`
  // on the initial setup request. `observer` must be non-null and must outlive
  // the connection.
  virtual void Connect(Observer* observer,
                       base::span<const ToolDefinition> complete_toolset) = 0;

  // Sends dynamic tool definitions to the backend server.
  virtual void SendToolSetUpdate(const std::vector<ToolDefinition>& tools) = 0;

  // Sends a chunk of signed PCM16 audio to the backend server.
  virtual void SendAudioChunk(base::span<const int16_t> audio_data) = 0;

  // Signals that the client audio input stream has paused or ended so the
  // server can flush buffered audio and finalize any active user turn.
  virtual void SendAudioStreamEnd() = 0;

  // Submits a user text query to the backend server.
  virtual void SendTextInput(const std::string& text) = 0;

  // Sends a page context update (shared tab context, restricted-page marker, or
  // cleared context) to the backend server.
  virtual void SendContextUpdate(PageContextUpdate update) = 0;

  // Reports the current playback status of model audio for `generation_id`.
  virtual void ReportPlaybackStatus(base::TimeDelta playback_progress,
                                    bool playback_complete,
                                    int64_t generation_id) = 0;

  // Closes the active session gracefully.
  virtual void Close() = 0;

  virtual bool is_transport_connected() const = 0;

  // Returns the backend-assigned session ID, or std::nullopt if a session
  // hasn't been connected yet.
  virtual std::optional<std::string> GetSessionId() const;
};

}  // namespace ttc

#endif  // COMPONENTS_TTC_APP_TTC_BACKEND_H_
