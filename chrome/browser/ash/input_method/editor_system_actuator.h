// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_INPUT_METHOD_EDITOR_SYSTEM_ACTUATOR_H_
#define CHROME_BROWSER_ASH_INPUT_METHOD_EDITOR_SYSTEM_ACTUATOR_H_

#include <memory>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "chrome/browser/ash/input_method/editor_consent_enums.h"
#include "chrome/browser/ash/input_method/editor_metrics_recorder.h"
#include "chrome/browser/ash/input_method/editor_text_insertion.h"
#include "chrome/browser/ash/input_method/editor_transition_enums.h"
#include "chromeos/ash/services/orca/public/mojom/orca_service.mojom.h"
#include "components/account_id/account_id.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "url/gurl.h"

namespace ui {
class TextInputClient;
}  // namespace ui

namespace ash::input_method {

class EditorSystemActuator : public orca::mojom::SystemActuator {
 public:
  class System {
   public:
    virtual ~System() = default;
    virtual void Announce(const std::u16string& message) = 0;
    virtual void ProcessConsentAction(ConsentAction consent_action) = 0;
    virtual void ShowUI() = 0;
    virtual void CloseUI() = 0;
    // Opens the editor UI after the user approved the consent in the consent
    // UI. Unlike the triggers from browser UI, this is requested by the editor
    // service.
    virtual void ContinueEditingAfterConsent() = 0;
    virtual EditorMetricsRecorder* GetMetricsRecorder() = 0;
    virtual size_t GetSelectedTextLength() = 0;
    // Returns the text input client captured when the user started the
    // current editor request, and clears it. Each user request allows at most
    // one insertion, and only after the user opened the editor UI for it.
    // Returns a null WeakPtr if there is no target, or if no insertion is
    // accepted for the current request.
    virtual base::WeakPtr<ui::TextInputClient> TakeInsertionTarget() = 0;
  };

  // `account_id` is the account of the user that the editor runs for.
  EditorSystemActuator(
      const AccountId& account_id,
      mojo::PendingAssociatedReceiver<orca::mojom::SystemActuator> receiver,
      System* system);
  ~EditorSystemActuator() override;

  // orca::mojom::SystemActuator overrides
  void InsertText(const std::string& text) override;
  void ApproveConsent() override;
  void DeclineConsent() override;
  void OpenUrlInNewWindow(const GURL& url) override;
  void ShowUI() override;
  void CloseUI() override;
  void SubmitFeedback(const std::string& description) override;
  void OnTrigger(orca::mojom::TriggerContextPtr trigger_context) override;
  void EmitMetricEvent(orca::mojom::MetricEvent metric_event) override;
  void OnInputContextUpdated(const GURL& url);

  // Relevant input events
  void OnFocus(int context_id);

  void SetNoticeTransitionAction(
      EditorNoticeTransitionAction transition_action);

 private:
  void QueueTextInsertion(std::string pending_text,
                          base::WeakPtr<ui::TextInputClient> target);

  const AccountId account_id_;
  mojo::AssociatedReceiver<orca::mojom::SystemActuator>
      system_actuator_receiver_;

  // Not owned by this class.
  raw_ptr<System> system_;

  // Possibly holds a queued text insertion operation. If a text insertion op
  // has been queued, then it will be inserted in the next focused text field.
  // Only one text insertion can be queued at a time, with new text insertions
  // overwriting previously queued insertions.
  std::unique_ptr<EditorTextInsertion> queued_text_insertion_;

  GURL current_url_;

  EditorNoticeTransitionAction notice_transition_action_ =
      EditorNoticeTransitionAction::kShowEditorPanel;

  base::OneShotTimer announcement_delay_;
  base::WeakPtrFactory<EditorSystemActuator> weak_ptr_factory_{this};
};

}  // namespace ash::input_method

#endif  // CHROME_BROWSER_ASH_INPUT_METHOD_EDITOR_SYSTEM_ACTUATOR_H_
