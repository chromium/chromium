// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_DICTATION_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_DICTATION_HANDLER_H_

#include <string>
#include <string_view>

#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "chrome/browser/ui/webui/settings/settings_page_ui_handler.h"
#include "media/mojo/mojom/speech_recognizer.mojom-shared.h"

namespace settings {

// WebUI message handler for Dictation settings.
// Handles shortcut hotkey configuration and on-device model support checks.
class DictationHandler : public SettingsPageUIHandler {
 public:
  DictationHandler();
  DictationHandler(const DictationHandler&) = delete;
  DictationHandler& operator=(const DictationHandler&) = delete;
  ~DictationHandler() override;

  // SettingsPageUIHandler implementation.
  void RegisterMessages() override;
  void OnJavascriptAllowed() override {}
  void OnJavascriptDisallowed() override;

 private:
  void HandleGetDictationShortcut(const base::ListValue& args);
  void HandleSetDictationShortcut(const base::ListValue& args);
  void HandleGetDictationPressAndHoldShortcut(const base::ListValue& args);
  void HandleSetDictationPressAndHoldShortcut(const base::ListValue& args);
  void HandleGetOnDeviceModelSupported(const base::ListValue& args);
  void OnGetOnDeviceModelSupported(const std::string& callback_id,
                                   media::mojom::AvailabilityStatus status);
  void HandleGetShortcutForPref(const base::ListValue& args,
                                std::string_view pref_name);
  void HandleSetShortcutForPref(const base::ListValue& args,
                                std::string_view pref_name);

  base::WeakPtrFactory<DictationHandler> weak_ptr_factory_{this};
};

}  // namespace settings

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_DICTATION_HANDLER_H_
