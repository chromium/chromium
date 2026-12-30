// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SEARCHBOX_SEARCHBOX_TEST_UTILS_H_
#define CHROME_BROWSER_UI_WEBUI_SEARCHBOX_SEARCHBOX_TEST_UTILS_H_

#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/test_omnibox_edit_model.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"
#include "chrome/browser/ui/webui/searchbox/lens_searchbox_client.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/mock_autocomplete_provider_client.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/omnibox/browser/test_omnibox_client.h"
#include "components/omnibox/composebox/composebox_query.mojom.h"
#include "realbox_handler.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/size.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup.mojom.h"
#include "components/tabs/public/mock_tab_interface.h"  // nogncheck crbug.com/40147906
#include "components/tabs/public/tab_interface.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

class MockBrowserWindowInterface;
class MockTabListInterface;
#endif

class Profile;

namespace content {
class WebContents;
}

#if !BUILDFLAG(IS_ANDROID)
void SetupMockBrowserWindowInterface(
    MockBrowserWindowInterface& window_interface,
    Profile* profile,
    BrowserWindowFeatures& features,
    ui::UnownedUserDataHost& user_data_host,
    tabs::MockTabInterface* active_tab = nullptr,
    content::WebContents* web_contents = nullptr);

void SetupMockTabListInterface(MockTabListInterface& tab_list,
                               tabs::MockTabInterface* active_tab = nullptr);

void SetupMockTabInterface(tabs::MockTabInterface& mock_tab,
                           content::WebContents* contents,
                           Profile* profile,
                           BrowserWindowInterface* window_interface = nullptr,
                           ui::UnownedUserDataHost* user_data_host = nullptr);
#endif

using testing::_;
using testing::DoAll;
using testing::Return;
using testing::ReturnRef;
using testing::SaveArg;

class MockSearchboxPage : public searchbox::mojom::Page {
 public:
  MockSearchboxPage();
  ~MockSearchboxPage() override;
  mojo::PendingRemote<searchbox::mojom::Page> BindAndGetRemote();
  mojo::Receiver<searchbox::mojom::Page> receiver_{this};

  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void,
              AutocompleteResultChanged,
              (searchbox::mojom::AutocompleteResultPtr));
  MOCK_METHOD(void,
              UpdateSelection,
              (searchbox::mojom::OmniboxPopupSelectionPtr,
               searchbox::mojom::OmniboxPopupSelectionPtr));
  MOCK_METHOD(void,
              StepSelection,
              (searchbox::mojom::SelectionDirection,
               searchbox::mojom::SelectionStep));
  MOCK_METHOD(void, OpenCurrentSelection, (ui::mojom::WindowOpenDisposition));
  MOCK_METHOD(void, SetAimButtonVisible, (bool visible));
  MOCK_METHOD(void,
              SetAimButtonConfig,
              (const std::string&,
               const std::string&,
               const std::string&,
               const GURL&));
  MOCK_METHOD(void, SetInputText, (const std::string& input_text));
  MOCK_METHOD(void, SetKeywordSpaceTriggeringEnabled, (bool));
  MOCK_METHOD(void,
              SetAvailableKeywordModels,
              (std::vector<searchbox::mojom::InputKeywordModelPtr>,
               const std::string&));
  MOCK_METHOD(void,
              SetThumbnail,
              (const std::string& thumbnail_url, bool is_deletable));
  MOCK_METHOD(void,
              OnContextualInputStatusChanged,
              (const base::UnguessableToken&,
               contextual_search::ContextUploadStatus,
               std::optional<contextual_search::ContextUploadErrorType>));
  MOCK_METHOD(void, OnTabStripChanged, ());
  MOCK_METHOD(void,
              OnInputStateChanged,
              (const omnibox::InputState&),
              (override));
  MOCK_METHOD(void,
              AddFileContext,
              (const base::UnguessableToken&,
               searchbox::mojom::SelectedFileInfoPtr));
  MOCK_METHOD(void,
              UpdateAutoSuggestedTabContext,
              (searchbox::mojom::TabInfoPtr,
               const std::optional<std::string>&));
  MOCK_METHOD(void, UpdateLensSearchEligibility, (bool eligible), (override));
  MOCK_METHOD(void, UpdateAimPopupEligibility, (bool eligible), (override));
#if !BUILDFLAG(IS_ANDROID)
  MOCK_METHOD(void, UpdateSmartTabSharingActive, (bool active), (override));
#endif
  MOCK_METHOD(void, UpdateContentSharingPolicy, (bool enabled), (override));
  MOCK_METHOD(void,
              OnPermissionPromptChanged,
              (bool, const gfx::Size&),
              (override));
  MOCK_METHOD(void, OnSpeechAudioLevelChanged, (float), (override));
  MOCK_METHOD(void,
              SetRestoredTabIds,
              (const std::vector<int32_t>& ids),
              (override));
  MOCK_METHOD(void,
              SetAimThreadRestoredTabs,
              (std::vector<searchbox::mojom::TabInfoPtr> tabs),
              (override));
  MOCK_METHOD(void, OnScreenshotMenuClosed, (), (override));
  MOCK_METHOD(void,
              SetFreState,
              (searchbox::mojom::FreStatePtr state),
              (override));
  MOCK_METHOD(void,
              UpdateProfileInfo,
              (const GURL&, const std::string&, const std::string&),
              (override));
  MOCK_METHOD(void,
              SetSearchEngineInfo,
              (searchbox::mojom::SearchEngineInfoPtr info),
              (override));
};

#if !BUILDFLAG(IS_ANDROID)
class MockOmniboxPopupPage : public omnibox_popup::mojom::Page {
 public:
  MockOmniboxPopupPage();
  ~MockOmniboxPopupPage() override;
  mojo::PendingRemote<omnibox_popup::mojom::Page> BindAndGetRemote();
  mojo::Receiver<omnibox_popup::mojom::Page> receiver_{this};

  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void, OnShow, (), (override));
  MOCK_METHOD(void, OnContextMenuClosed, (), (override));
  MOCK_METHOD(void,
              SetInputState,
              (omnibox_popup::mojom::OmniboxInputStatePtr state),
              (override));
  MOCK_METHOD(void, SetPrefersUrlInput, (bool prefers_url_input), (override));
  MOCK_METHOD(
      void,
      SetFocus,
      (bool is_focused, bool query_zps, bool select_all, bool show_full_url),
      (override));
  MOCK_METHOD(void, ClearAutocompleteMatches, (), (override));
  MOCK_METHOD(void, ClearPopup, (ClearPopupCallback callback), (override));
  MOCK_METHOD(void,
              SetDefaultSearchProvider,
              (const std::string& default_icon_path,
               omnibox_popup::mojom::PlaceholderType placeholder_type,
               const std::string& search_engine_name),
              (override));
  MOCK_METHOD(void,
              FocusSearchWithDefaultSearchEngineKeywordMode,
              (),
              (override));
  MOCK_METHOD(void, SetScreenOrigin, (const gfx::Point& origin), (override));
};
#endif

class MockAutocompleteController : public AutocompleteController {
 public:
  MockAutocompleteController(
      std::unique_ptr<AutocompleteProviderClient> provider_client,
      int provider_types);
  ~MockAutocompleteController() override;
  MockAutocompleteController(const MockAutocompleteController&) = delete;
  MockAutocompleteController& operator=(const MockAutocompleteController&) =
      delete;

  // AutocompleteController:
  MOCK_METHOD(void, Start, (const AutocompleteInput&), (override));
};

class MockOmniboxEditModel : public OmniboxEditModel {
 public:
  explicit MockOmniboxEditModel(OmniboxController* omnibox_controller);
  ~MockOmniboxEditModel() override;
  MockOmniboxEditModel(const MockOmniboxEditModel&) = delete;
  MockOmniboxEditModel& operator=(const MockOmniboxEditModel&) = delete;

  // OmniboxEditModel:
  MOCK_METHOD(void, SetUserText, (const std::u16string&), (override));
  MOCK_METHOD(void, OpenAiMode, (AimActivation), (override));
  MOCK_METHOD(void, OnPaste, (), (override));
  MOCK_METHOD(bool,
              OnAfterPossibleChange,
              (const OmniboxView::StateChanges& state_changes,
               bool allow_keyword_ui_change),
              (override));
  MOCK_METHOD(void, OnChanged, (), (override));
};

class MockLensSearchboxClient : public LensSearchboxClient {
 public:
  MockLensSearchboxClient();
  ~MockLensSearchboxClient() override;
  MockLensSearchboxClient(const MockLensSearchboxClient&) = delete;
  MockLensSearchboxClient& operator=(const MockLensSearchboxClient&) = delete;

  // LensSearchboxClient:
  MOCK_METHOD(const GURL&, GetPageURL, (), (override, const));
  MOCK_METHOD(SessionID, GetTabId, (), (override, const));
  MOCK_METHOD(metrics::OmniboxEventProto::PageClassification,
              GetPageClassification,
              (),
              (override, const));
  MOCK_METHOD(std::string&, GetThumbnail, (), (override));
  MOCK_METHOD(lens::proto::LensOverlaySuggestInputs,
              GetLensSuggestInputs,
              (),
              (override, const));
  MOCK_METHOD(void, OnTextModified, (), (override));
  MOCK_METHOD(void, OnThumbnailRemoved, (), (override));
  MOCK_METHOD(void,
              OnSuggestionAccepted,
              (const GURL&, omnibox::AutocompleteMatchType, bool),
              (override));
  MOCK_METHOD(void, OnFocusChanged, (bool focused), (override));
  MOCK_METHOD(void, OnPageBound, (), (override));
  MOCK_METHOD(void, ShowGhostLoaderErrorState, (), (override));
  MOCK_METHOD(void, OnZeroSuggestShown, (), (override));
};

class MockTabContextualizationController
    : public lens::TabContextualizationController {
 public:
  explicit MockTabContextualizationController(
      tabs::TabInterface* tab_interface);
  ~MockTabContextualizationController() override;

  MOCK_METHOD(bool, GetInitialPageContextEligibility, (), (override));
  MOCK_METHOD(void,
              GetPageContext,
              (GetPageContextCallback callback),
              (override));
  MOCK_METHOD(void,
              CaptureScreenshot,
              (std::optional<lens::ImageEncodingOptions> image_options,
               CaptureScreenshotCallback callback),
              (override));
};

#endif  // CHROME_BROWSER_UI_WEBUI_SEARCHBOX_SEARCHBOX_TEST_UTILS_H_
