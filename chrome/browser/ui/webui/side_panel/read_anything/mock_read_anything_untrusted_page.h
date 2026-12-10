// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_READ_ANYTHING_MOCK_READ_ANYTHING_UNTRUSTED_PAGE_H_
#define CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_READ_ANYTHING_MOCK_READ_ANYTHING_UNTRUSTED_PAGE_H_

#include <cstdint>
#include <string>
#include <vector>

#include "base/values.h"
#include "build/build_config.h"
#include "chrome/common/read_anything/read_anything.mojom.h"
#include "chrome/common/read_anything/read_anything_webui_enums.mojom-shared.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/accessibility/ax_event.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/ax_tree_update.h"
#include "url/gurl.h"

class MockReadAnythingUntrustedPage
    : public read_anything::mojom::UntrustedPage {
 public:
  MockReadAnythingUntrustedPage();
  ~MockReadAnythingUntrustedPage() override;

  mojo::PendingRemote<read_anything::mojom::UntrustedPage> BindAndGetRemote();

  MOCK_METHOD(void,
              AccessibilityEventReceived,
              (const ui::AXTreeID& tree_id,
               const std::vector<ui::AXTreeUpdate>& updates,
               const std::vector<ui::AXEvent>& events),
              (override));
  MOCK_METHOD(void,
              OnGetVoicePackInfo,
              (read_anything::mojom::VoicePackInfoPtr voice_pack_info),
              (override));
  MOCK_METHOD(void,
              OnActiveAXTreeIDChanged,
              (const ui::AXTreeID& tree_id, int64_t ukm_source_id, bool is_pdf),
              (override));
  MOCK_METHOD(void, OnAXTreeDestroyed, (const ui::AXTreeID&), (override));
  MOCK_METHOD(void, SetLanguageCode, (const std::string&), (override));
#if BUILDFLAG(IS_CHROMEOS)
  MOCK_METHOD(void, OnDeviceLocked, (), (override));
#else
  MOCK_METHOD(void, OnTtsEngineInstalled, (), (override));
#endif
  MOCK_METHOD(void, SetDefaultLanguageCode, (const std::string&), (override));
  MOCK_METHOD(void,
              OnSettingsRestoredFromPrefs,
              (read_anything::mojom::LineSpacing line_spacing,
               read_anything::mojom::LetterSpacing letter_spacing,
               const std::string& font,
               double font_size,
               bool links_enabled,
               bool images_enabled,
               read_anything::mojom::Colors color,
               double speech_rate,
               base::DictValue voices,
               base::ListValue languages_enabled_in_pref,
               read_anything::mojom::HighlightGranularity granularity,
               read_anything::mojom::LineFocus last_non_disabled_line_focus,
               bool line_focus_enabled),
              (override));
  MOCK_METHOD(void, ScreenAIServiceReady, (), (override));
  MOCK_METHOD(void,
              OnReadingModeHidden,
              (bool tab_active,
               read_anything::mojom::ReadAnythingWebUiOwner web_ui_owner),
              (override));
  MOCK_METHOD(void, OnTabWillDetach, (), (override));
  MOCK_METHOD(void, OnTabMuteStateChange, (bool muted), (override));
  MOCK_METHOD(void,
              OnImageDataDownloaded,
              (const ui::AXTreeID&, int32_t, const SkBitmap&),
              (override));
  MOCK_METHOD(void, OnPinStatusReceived, (bool pin_state), (override));
  MOCK_METHOD(void,
              UpdateContent,
              (const std::string& title, const std::string& content),
              (override));
  MOCK_METHOD(void,
              OnReadabilityDistillationStateChanged,
              (read_anything::mojom::ReadAnythingDistillationState state),
              (override));
  MOCK_METHOD(void,
              OnMainFrameSameDocumentNavigation,
              (const GURL& url),
              (override));
  MOCK_METHOD(void,
              OnReadingModeShown,
              (read_anything::mojom::ReadAnythingOpenTrigger open_trigger,
               read_anything::mojom::ReadAnythingWebUiOwner web_ui_owner),
              (override));
  MOCK_METHOD(void,
              OnPresentationTransitioned,
              (read_anything::mojom::ReadAnythingOpenTrigger open_trigger,
               read_anything::mojom::ReadAnythingWebUiOwner web_ui_owner),
              (override));
  MOCK_METHOD(void,
              OnTranslationStateChanged,
              (bool is_translated),
              (override));
  MOCK_METHOD(void, OnTranslationFailed, (), (override));

  mojo::Receiver<read_anything::mojom::UntrustedPage> receiver_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_READ_ANYTHING_MOCK_READ_ANYTHING_UNTRUSTED_PAGE_H_
