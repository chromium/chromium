// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_CONTEXT_MENU_CONTROLLER_H_
#define CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_CONTEXT_MENU_CONTROLLER_H_

#include <map>
#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/mojom/omnibox_everywhere.mojom-forward.h"
#include "components/contextual_search/input_state_model.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/omnibox_metrics_utils.h"
#include "components/omnibox/composebox/composebox_query.mojom.h"
#include "ui/base/models/image_model.h"
#include "ui/menus/simple_menu_model.h"
#include "url/gurl.h"

inline constexpr char kClassicContextTypeHistogramPrefix[] =
    "Omnibox.AimEntrypoint.ClassicPopup.ContextualElement";
inline constexpr char kAimContextTypeHistogramPrefix[] =
    "Omnibox.AimEntrypoint.AimPopup.ContextualElement";

class FaviconService;
class OmniboxPopupFileSelector;
class OmniboxPopupUI;
class OmniboxEditModel;
class OmniboxController;
class ContextualSearchboxHandler;
class OmniboxContextMenuControllerPecBrowserTest;
class OmniboxContextMenuControllerPecBrowserTestWithFlagsDisabled;
class OmniboxEverywhereUI;

namespace favicon_base {
struct FaviconImageResult;
}  // namespace favicon_base

namespace ui {
class ImageModel;
}  // namespace ui

namespace lens {
enum class MimeType;
}  // namespace lens

namespace omnibox {
enum ToolMode : int;
}  // namespace omnibox

namespace content {
class WebContents;
}  // namespace content

namespace contextual_search {
class ContextualSearchSessionHandle;
enum class ContextUploadErrorType;
}  // namespace contextual_search

class OmniboxContextMenuController;

// Child class to override custom font in submenu.
class TabSimpleMenuModel : public ui::SimpleMenuModel {
 public:
  explicit TabSimpleMenuModel(OmniboxContextMenuController* controller);

  const gfx::FontList* GetLabelFontListAt(size_t index) const override;
  std::optional<ui::ColorId> GetForegroundColorId(size_t index) override;
  std::optional<ui::ColorId> GetSelectedBackgroundColorId(
      size_t index) override;

 private:
  raw_ptr<OmniboxContextMenuController> controller_;
};

// OmniboxContextMenuController creates and manages state for the context menu
// shown for the omnibox.
class OmniboxContextMenuController : public ui::SimpleMenuModel::Delegate {
 public:
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kDeepResearchIdForTesting);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kFirstTabMenuItemIdForTesting);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kSecondTabMenuItemIdForTesting);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kImageUploadMenuItemIdForTesting);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kFileUploadMenuItemIdForTesting);
  // Identifies the "Add tabs" / "Sharing n tabs" parent item that opens the
  // shared tabs submenu. `kFirstTabMenuItemIdForTesting` lives inside that
  // submenu, so tests must select this item first to make the tab rows
  // reachable.
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kSharedTabsSubmenuIdForTesting);
  // Identifies the standalone current/recent tab row when the single tab
  // menu item arm of context management is enabled.
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kSingleTabMenuItemIdForTesting);
  // If `contextual_searchbox_handler` is provided (primarily for dependency
  // injection in unit tests), it will be used instead of looking up the active
  // handler dynamically from `web_contents`.
  explicit OmniboxContextMenuController(
      OmniboxPopupFileSelector* file_selector,
      content::WebContents* web_contents,
      ContextualSearchboxHandler* contextual_searchbox_handler = nullptr);
  struct TabInfo {
    int tab_id;
    std::u16string title;
    GURL url;
    base::TimeTicks last_active;
    bool is_active_tab = false;
    bool is_checked = false;
    bool from_single_tab_menu_item = false;
  };

  OmniboxContextMenuController(const OmniboxContextMenuController&) = delete;
  OmniboxContextMenuController& operator=(const OmniboxContextMenuController&) =
      delete;

  ~OmniboxContextMenuController() override;

  ui::SimpleMenuModel* menu_model() { return menu_model_.get(); }
  ui::SimpleMenuModel* shared_tabs_menu_model() {
    return shared_tabs_menu_model_.get();
  }

  void ExecuteCommand(int command_id, int event_flags) override;
  // Runs the item for `input_type`, `tool` or `model`, whichever is
  // specified, in that order of precedence. Used by the WebUI context menu,
  // which renders the items itself and only reports the picked item. Only runs
  // items the input state allows and enables, matching `menu_model()` and
  // `IsCommandIdEnabled()`. If the input state hasn't arrived yet, runs the
  // item once it arrives, if it allows the item.
  void ExecuteWebUIMenuAction(omnibox::InputType input_type,
                              omnibox::ToolKey tool,
                              omnibox::ModelKey model);
  bool IsCommandIdEnabled(int command_id) const override;
  bool IsCommandIdVisible(int command_id) const override;
  std::u16string GetTooltipForCommandId(int command_id) const;
  void AddTabContext(const TabInfo& tab_info);
  static void UpdateSearchboxContext(
      content::WebContents* web_contents,
      std::optional<TabInfo> tab_info,
      std::optional<omnibox::ToolMode> tool_mode,
      std::vector<searchbox::mojom::SearchContextAttachmentPtr> attachments =
          {});
  // Handles adding file context selected from the file picker to either
  // OmniboxEverywhereUI or SearchboxContextData / popup AIM handler.
  static void AddFileContext(
      content::WebContents* web_contents,
      lens::MimeType mime_type,
      const std::string& image_data_url,
      const std::string& file_name,
      const std::string& mime_string,
      base::expected<base::UnguessableToken,
                     contextual_search::ContextUploadErrorType> result);
  // Handles the response from the Drive picker upload flow. Updates the
  // searchbox context with files/errors. Ignores cancellations to preserve
  // existing contexts.
  static void HandleDriveUploadResponse(
      bool was_ai_mode_open,
      base::WeakPtr<content::WebContents> web_contents,
      searchbox::mojom::DriveUploadResponsePtr response);

  static void RecordContextMenuItemSelection(const std::string& prefix,
                                             omnibox::ContextType context_type);

  static OmniboxController* GetOmniboxController(
      content::WebContents* web_contents);
  static OmniboxPopupUI* GetOmniboxPopupUI(content::WebContents* web_contents);
  static OmniboxEverywhereUI* GetOmniboxEverywhereUI(
      content::WebContents* web_contents);
  static ContextualSearchboxHandler* GetContextualSearchboxHandler(
      content::WebContents* web_contents);
  static contextual_search::ContextualSearchSessionHandle*
  GetOrCreateContextualSessionHandle(content::WebContents* web_contents);

  std::optional<size_t> GetMaxTabSuggestions() const;
  bool IsTabCommandId(int command_id) const;

  ContextualSearchboxHandler* GetComposeboxHandler() const;
  ContextualSearchboxHandler* GetOmniboxHandler() const;

 private:
  friend class TabSimpleMenuModel;
  friend class OmniboxContextMenuControllerTest;
  friend class TestOmniboxContextMenuController;
  FRIEND_TEST_ALL_PREFIXES(OmniboxContextMenuControllerPecBrowserTest,
                           ModelPickerCheckmark);
  FRIEND_TEST_ALL_PREFIXES(
      OmniboxContextMenuControllerPecBrowserTestWithFlagsDisabled,
      VerifyModelPickerCheckmark_FlagOff);

  FRIEND_TEST_ALL_PREFIXES(OmniboxContextMenuControllerTest,
                           GetMaxTabSuggestions_UsesServerLimit);
  FRIEND_TEST_ALL_PREFIXES(OmniboxContextMenuControllerTest,
                           GetIconForInputType_Drive);
  FRIEND_TEST_ALL_PREFIXES(OmniboxContextMenuControllerTest,
                           ExecuteCommand_DriveInputType);
  FRIEND_TEST_ALL_PREFIXES(OmniboxContextMenuControllerTest,
                           IsTabCommandId_HandlesInfinity);

  // Keeps track of various bits of info that are necessary to dynamically
  // render the contents of the context menu, based on the InputState received
  // from the AIM eligibility service.
  struct MenuItemInfo {
    bool enabled = false;
    std::u16string menu_label;
    ui::ImageModel menu_icon;
    std::u16string tooltip;
  };

  // Initializes the various data structures needed to dynamically render the
  // context menu.
  void InitializeMenuItemInfo();
  // Constructs the context menu UI using the imperative SimpleMenuModel API.
  void BuildMenu();
  // Adds an item with the given command ID, label, and icon to the menu.
  void AddItemWithIcon(int command_id,
                       const std::u16string& label,
                       const ui::ImageModel& icon);
  // Adds a separator to the menu.
  void AddSeparator();
  // Adds recent tabs as items to the menu.
  void AddRecentTabItems();
  std::optional<size_t> GetSingleTabIndex(
      const std::vector<TabInfo>& tabs) const;
  // Adds the standalone single tab menu item for `tab` directly to the main
  // menu.
  void AddSingleTabItem(const TabInfo& tab, int tab_command_id);
  // Maps `IDC_OMNIBOX_CONTEXT_SINGLE_TAB` to the command ID of the tab it
  // aliases. All other command IDs are returned unchanged.
  int ResolveCommandId(int command_id) const;
  // Adds the contextual input items to the menu.
  void AddContextualInputItems();
  // Adds the tool items to the menu.
  void AddToolItems();
  // Adds the model picker items to the menu.
  void AddModelPickerItems();
  // Adds a title with a localized string to the menu.
  void AddTitleWithStringId(int localization_id);
  // Gets the most recent tabs.
  virtual std::vector<OmniboxContextMenuController::TabInfo> GetRecentTabs()
      const;
  std::u16string GetShareTabsTooltip() const;
  // Adds the tabs favicon to the menu.
  void AddTabFavicon(int command_id,
                     const GURL& url,
                     const std::u16string& label);
  // Callback for when the tab favicon is available.
  void OnFaviconDataAvailable(
      int command_id,
      const favicon_base::FaviconImageResult& image_result);
  // An item picked in the WebUI context menu. See `ExecuteWebUIMenuAction()`.
  struct WebUIMenuAction {
    omnibox::InputType input_type;
    omnibox::ToolKey tool;
    omnibox::ModelKey model;
  };
  bool IsWebUIMenuActionEnabled(const WebUIMenuAction& action) const;
  void RunWebUIMenuAction(const WebUIMenuAction& action, bool allow_defer);

  // Runs an input, tool or model item from the input state. Shared by the
  // native menu, through `ExecuteCommand()`, and the WebUI menu, through
  // `ExecuteWebUIMenuAction()`. Callers check that the item is enabled.
  void AddInput(omnibox::InputType input_type);
  void SelectTool(omnibox::ToolKey tool);
  void SelectModel(omnibox::ModelKey model);

  void PreserveAimPopupContextOnClose();
  void OnInputStateChanged(const omnibox::InputState& new_state);

  void UpdateSearchboxContextToolMode(omnibox::ToolMode tool_mode);

  virtual bool IsContentSharingEnabled() const;

  virtual bool IsTabContextEnabled() const;

  omnibox::ContextType CommandIdToEnum(int command_id) const;

  void RecordContextMenuItemSelection(const std::string& prefix,
                                      int command_id);

  /* Helpers for InputType input_state fields. */
  const omnibox::InputTypeConfig* GetInputTypeConfig(
      omnibox::InputType input_type) const;
  bool IsInputTypeEnabled(omnibox::InputType input_type) const;
  std::u16string GetMenuLabelForInputType(omnibox::InputType input_type) const;
  ui::ImageModel GetIconForInputType(omnibox::InputType input_type) const;

  /* Helpers for ToolMode input_state fields. */
  const omnibox::ToolConfig* GetToolConfig(omnibox::ToolKey tool) const;
  std::optional<omnibox::SectionConfig> GetToolSectionConfig() const;
  bool IsToolEnabled(omnibox::ToolKey tool) const;
  std::u16string GetMenuLabelForTool(omnibox::ToolKey tool) const;
  ui::ImageModel GetIconForTool(omnibox::ToolKey tool) const;
  std::u16string GetTooltipForTool(omnibox::ToolKey tool) const;

  /* Helpers for ModelMode input_state fields. */
  const omnibox::ModelConfig* GetModelConfig(omnibox::ModelKey model) const;
  std::optional<omnibox::SectionConfig> GetModelSectionConfig() const;
  bool IsModelEnabled(omnibox::ModelKey model) const;
  std::u16string GetMenuLabelForModel(omnibox::ModelKey model) const;
  ui::ImageModel GetIconForModel(omnibox::ModelKey model) const;
  std::u16string GetTooltipForModel(omnibox::ModelKey model) const;

  OmniboxController* GetOmniboxController() const;
  OmniboxEditModel* GetEditModel();
  void OpenAiMode(
      OmniboxEditModel::AimActivation activation,
      omnibox_everywhere::mojom::ComposeboxInitialStatePtr initial_state);
  // Selects `tool_mode` or `model_mode` in the searchbox handler and records
  // the selection. Without a handler, which happens before the AI Mode page
  // loads, adds the selection to the pending searchbox context, which the
  // page receives and applies when it is shown.
  void SetActiveToolMode(omnibox::ToolKey tool_mode);
  void SetActiveModelMode(omnibox::ModelKey model_mode);
  virtual OmniboxPopupUI* GetOmniboxPopupUI() const;
  virtual bool IsLoomnibox() const;
  virtual ContextualSearchboxHandler* GetContextualSearchboxHandler() const;
  contextual_search::ContextualSearchSessionHandle*
  GetOrCreateContextualSessionHandle() const;
  bool IsAimPopupOpen() const;
  Profile* GetProfile() const;

  std::unique_ptr<TabSimpleMenuModel> menu_model_;
  std::unique_ptr<TabSimpleMenuModel> shared_tabs_menu_model_;
  base::WeakPtr<OmniboxPopupFileSelector> file_selector_;
  base::WeakPtr<content::WebContents> web_contents_;
  raw_ptr<ContextualSearchboxHandler> contextual_searchbox_handler_ = nullptr;
  raw_ptr<OmniboxEditModel> edit_model_;

  // Needed for using FaviconService.
  base::CancelableTaskTracker cancelable_task_tracker_;
  raw_ptr<FaviconService> favicon_service_;
  int next_command_id_ = 0;
  int min_tools_and_models_command_id_ = 0;
  std::optional<int> single_tab_command_id_;

  omnibox::InputState input_state_;
  // A WebUI menu action waiting for the input state. See
  // `ExecuteWebUIMenuAction()`.
  std::optional<WebUIMenuAction> pending_webui_menu_action_;
  // Whether `input_state_` holds a state from the searchbox handler.
  bool input_state_received_ = false;

  std::map<omnibox::InputType, MenuItemInfo> input_type_info_;
  std::map<int, omnibox::InputType> input_type_for_command_id_;

  std::map<omnibox::ToolKey, MenuItemInfo> tool_info_;
  std::map<int, omnibox::ToolKey> tool_for_command_id_;

  std::map<omnibox::ModelKey, MenuItemInfo> model_info_;
  std::map<int, omnibox::ModelKey> model_for_command_id_;

  mutable std::optional<std::vector<OmniboxContextMenuController::TabInfo>>
      cached_recent_tabs_;

  base::CallbackListSubscription input_state_subscription_;

  base::WeakPtrFactory<OmniboxContextMenuController> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_CONTEXT_MENU_CONTROLLER_H_
