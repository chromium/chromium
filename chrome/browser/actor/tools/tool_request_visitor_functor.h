// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_TOOL_REQUEST_VISITOR_FUNCTOR_H_
#define CHROME_BROWSER_ACTOR_TOOLS_TOOL_REQUEST_VISITOR_FUNCTOR_H_

#include "chrome/browser/actor/tools/autofill/attempt_form_filling/attempt_form_filling_tool_request.h"
#include "chrome/browser/actor/tools/bookmark_management_tool_request.h"
#include "chrome/browser/actor/tools/click_tool_request.h"
#include "chrome/browser/actor/tools/drag_and_release_tool_request.h"
#include "chrome/browser/actor/tools/execute_js_tool_request.h"
#include "chrome/browser/actor/tools/file_upload_tool_request.h"
#include "chrome/browser/actor/tools/find_and_highlight_tool_request.h"
#include "chrome/browser/actor/tools/gemini_panel_tool_request.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool_request.h"
#include "chrome/browser/actor/tools/get_screenshot_tool_request.h"
#include "chrome/browser/actor/tools/history_tool_request.h"
#include "chrome/browser/actor/tools/load_and_extract_content_tool_request.h"
#include "chrome/browser/actor/tools/media_control_tool_request.h"
#include "chrome/browser/actor/tools/move_mouse_tool_request.h"
#include "chrome/browser/actor/tools/navigate_tool_request.h"
#include "chrome/browser/actor/tools/one_time_token/attempt_otp_filling_tool_request.h"
#include "chrome/browser/actor/tools/open_known_page_tool_request.h"
#include "chrome/browser/actor/tools/open_url_tool_request.h"
#include "chrome/browser/actor/tools/password_manager/attempt_login/attempt_login_tool_request.h"
#include "chrome/browser/actor/tools/password_manager/change_password/change_password_tool_request.h"
#include "chrome/browser/actor/tools/perform_search_tool_request.h"
#include "chrome/browser/actor/tools/script_tool_request.h"
#include "chrome/browser/actor/tools/scroll_to_tool_request.h"
#include "chrome/browser/actor/tools/scroll_tool_request.h"
#include "chrome/browser/actor/tools/select_tool_request.h"
#include "chrome/browser/actor/tools/site_based_search_tool_request.h"
#include "chrome/browser/actor/tools/switch_tab_tool_request.h"
#include "chrome/browser/actor/tools/tab_management_tool_request.h"
#include "chrome/browser/actor/tools/template_url_search_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/translate_page_tool_request.h"
#include "chrome/browser/actor/tools/type_tool_request.h"
#include "chrome/browser/actor/tools/undo_close_tab_tool_request.h"
#include "chrome/browser/actor/tools/wait_tool_request.h"
#include "chrome/browser/actor/tools/window_management_tool_request.h"
#include "chrome/common/buildflags.h"

namespace actor {

class ToolRequestVisitorFunctor {
 public:
  virtual void Apply(const ActivateTabToolRequest&) = 0;
  virtual void Apply(const ActivateWindowToolRequest&) = 0;
  virtual void Apply(const AddBookmarkToolRequest&) = 0;
  virtual void Apply(const AttemptLoginToolRequest&) = 0;
  virtual void Apply(const AttemptFormFillingToolRequest&) = 0;
  virtual void Apply(const AttemptOtpFillingToolRequest&) = 0;
  virtual void Apply(const ChangePasswordToolRequest&) = 0;
  virtual void Apply(const ClickToolRequest&) = 0;
  virtual void Apply(const CloseGeminiPanelToolRequest&) = 0;
  virtual void Apply(const CloseTabToolRequest&) = 0;
  virtual void Apply(const CloseWindowToolRequest&) = 0;
  virtual void Apply(const CreateTabToolRequest&) = 0;
  virtual void Apply(const CreateWindowToolRequest&) = 0;
  virtual void Apply(const DragAndReleaseToolRequest&) = 0;
  virtual void Apply(const EnterFullscreenToolRequest&) = 0;
  virtual void Apply(const ExitFullscreenToolRequest&) = 0;
  virtual void Apply(const FileUploadToolRequest&) = 0;
  virtual void Apply(const FindAndHighlightToolRequest&) = 0;
  virtual void Apply(const ExecuteJsToolRequest&) = 0;
  virtual void Apply(const GetPointerToolRequest&) = 0;
  virtual void Apply(const GetScreenshotToolRequest&) = 0;
  virtual void Apply(const HistoryBackToolRequest&) = 0;
  virtual void Apply(const HistoryForwardToolRequest&) = 0;
#if !BUILDFLAG(SKIP_ANDROID_UNMIGRATED_ACTOR_FILES)
  virtual void Apply(const LoadAndExtractContentToolRequest&) = 0;
#endif
  virtual void Apply(const MoveMouseToolRequest&) = 0;
  virtual void Apply(const NavigateToolRequest&) = 0;
  virtual void Apply(const OpenKnownPageToolRequest&) = 0;
  virtual void Apply(const OpenUrlToolRequest&) = 0;
  virtual void Apply(const PauseMediaToolRequest&) = 0;
  virtual void Apply(const PerformSearchToolRequest&) = 0;
  virtual void Apply(const PlayMediaToolRequest&) = 0;
  virtual void Apply(const PromptGeminiPanelToolRequest&) = 0;
  virtual void Apply(const ReloadPageToolRequest&) = 0;
  virtual void Apply(const RemoveBookmarkToolRequest&) = 0;
  virtual void Apply(const ScriptToolRequest&) = 0;
  virtual void Apply(const ScrollPageToolRequest&) = 0;
  virtual void Apply(const ScrollToolRequest&) = 0;
  virtual void Apply(const ScrollToToolRequest&) = 0;
  virtual void Apply(const SeekMediaToolRequest&) = 0;
  virtual void Apply(const SelectToolRequest&) = 0;
  virtual void Apply(const SiteBasedSearchToolRequest&) = 0;
  virtual void Apply(const SwitchTabToolRequest&) = 0;
  virtual void Apply(const TemplateUrlSearchToolRequest&) = 0;
  virtual void Apply(const TranslatePageToolRequest&) = 0;
  virtual void Apply(const TypeToolRequest&) = 0;
  virtual void Apply(const UndoCloseTabToolRequest&) = 0;
  virtual void Apply(const WaitToolRequest&) = 0;
};
}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_TOOL_REQUEST_VISITOR_FUNCTOR_H_
