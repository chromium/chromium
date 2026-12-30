// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_TTC_KEYED_SERVICE_H_
#define CHROME_BROWSER_TTC_CORE_TTC_KEYED_SERVICE_H_

#include <memory>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/supports_user_data.h"
#include "base/types/pass_key.h"
#include "chrome/browser/ttc/app/public/audio_controller.h"
#include "chrome/browser/ttc/core/states.h"
#include "components/keyed_service/core/keyed_service.h"

class BrowserWindowInterface;
class Profile;

namespace actor {
class EnterprisePolicyChecker;
namespace ui {
class ActorUiStateManagerInterface;
}  // namespace ui
}  // namespace actor

namespace content {
class BrowserContext;
class WebContents;
}  // namespace content

namespace ttc {

class Conversation;
class JournalTraceSaver;
class PointerTracker;
class SessionController;
class SessionControllerImpl;
class SessionJournalImpl;
class SessionView;
class SessionViewDelegate;
class TtcEvalHarness;

// SupportsUserData lets platform-specific bridges (e.g. the Android JNI
// bridge) attach themselves to the service so they share its lifetime.
class TtcKeyedService : public KeyedService, public base::SupportsUserData {
 public:
  // Creates the Conversation used by a session.
  using ConversationFactory = base::RepeatingCallback<std::unique_ptr<
      Conversation>(SessionController&, std::unique_ptr<AudioController>)>;

  static TtcKeyedService* Get(content::BrowserContext* context);

  // The default ConversationFactory creates a ConversationImpl. Tests can pass
  // in a factory to provide mock/fake objects.
  explicit TtcKeyedService(
      Profile* profile,
      ConversationFactory conversation_factory = ConversationFactory());
  TtcKeyedService(const TtcKeyedService&) = delete;
  TtcKeyedService& operator=(const TtcKeyedService&) = delete;
  ~TtcKeyedService() override;

  // KeyedService:
  void Shutdown() override;

  bool IsEnabled() const;

  ServiceState GetState() const;

  // Starts a new session. Caller must ensure IsEnabled() is true and no session
  // is currently active in this profile. Only one session runs at a time in the
  // whole browser, so this first ends the active session of another profile, if
  // there is one. If `audio_controller` is provided, it is used instead of the
  // default production AudioControllerImpl.
  void StartSession(
      std::unique_ptr<AudioController> audio_controller = nullptr);

  // Ends the active session. After this call, session_controller() is nullptr.
  // This is a no-op if no session is currently in progress.
  void EndSession();

  base::CallbackListSubscription RegisterStateChangedCallback(
      base::RepeatingCallback<void(ServiceState)> callback);

  bool is_session_active() const { return session_controller_ != nullptr; }

  Profile* profile() { return profile_; }

  // Creates the Conversation for a session. Never returns null.
  std::unique_ptr<Conversation> MakeConversation(
      base::PassKey<SessionControllerImpl>,
      SessionController& session_controller,
      std::unique_ptr<AudioController> audio_controller = nullptr);

  // Creates the SessionView for a session. Never returns null.
  std::unique_ptr<SessionView> MakeSessionView(
      base::PassKey<SessionControllerImpl>,
      SessionViewDelegate& delegate);

  // Prompts the user for a destination file and writes a snapshot of `journal`
  // to it. Used only for developer debugging.
  void SaveDebugTrace(base::PassKey<SessionControllerImpl>,
                      content::WebContents* web_contents,
                      BrowserWindowInterface* browser,
                      SessionJournalImpl& journal);

  // The active session's controller, or null if there's none.
  SessionControllerImpl* session_controller();

  // The active session's pointer tracker, for the eval harness to simulate a
  // pointer. Null if there's no session or it does not track the pointer.
  PointerTracker* GetPointerTracker(base::PassKey<TtcEvalHarness>);

  // The active session's lifecycle state, or kFinished if there's no session.
  SessionLifecycle GetSessionLifecycle() const;

  // Mutes or unmutes the active session's microphone. Returns whether the state
  // changed: false if there's no live session, or the microphone already was in
  // that state.
  bool SetMicMuted(bool muted);
  // Whether the user muted the active session's microphone. False if there's no
  // session.
  bool IsMicMuted() const;
  // The party currently speaking in the active session. kIdle if there's no
  // session.
  Speaker GetSpeaker() const;

  // Whether the active session records an in-memory debug trace that can be
  // saved. False if there's no session.
  bool CanSaveActiveSessionDebugTrace() const;
  // Prompts the user for a destination file and saves the active session's
  // in-memory debug trace. No-op if it can't be saved.
  void SaveActiveSessionDebugTrace();

  // The ActorUiStateManagerInterface implementation used by actor tasks created
  // for TTC sessions.
  actor::ui::ActorUiStateManagerInterface& actor_ui_state_manager();

  // The EnterprisePolicyChecker used for policy gating in TTC sessions.
  const actor::EnterprisePolicyChecker* enterprise_policy_checker() const;
  void SetEnterprisePolicyCheckerForTesting(
      std::unique_ptr<actor::EnterprisePolicyChecker> checker);

  base::WeakPtr<TtcKeyedService> GetWeakPtr();

 private:
  raw_ptr<Profile> profile_;
  ConversationFactory conversation_factory_;
  std::unique_ptr<actor::EnterprisePolicyChecker> enterprise_policy_checker_;
  // Must outlive `session_controller_`, which indirectly holds a reference to
  // it, as do the actor tasks created during a session.
  std::unique_ptr<actor::ui::ActorUiStateManagerInterface>
      actor_ui_state_manager_;
  std::unique_ptr<JournalTraceSaver> journal_trace_saver_;
  std::unique_ptr<SessionControllerImpl> session_controller_;

  base::RepeatingCallbackList<void(ServiceState)> state_changed_callbacks_;

  base::WeakPtrFactory<TtcKeyedService> weak_ptr_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_TTC_KEYED_SERVICE_H_
