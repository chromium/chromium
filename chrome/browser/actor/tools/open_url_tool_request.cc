// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/open_url_tool_request.h"

#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "chrome/browser/actor/composite_tool_dispatcher.h"
#include "chrome/browser/actor/execution_engine_dispatcher.h"
#include "chrome/browser/actor/tools/dry_run_tool_request_adapter.h"
#include "chrome/browser/actor/tools/navigate_tool_request.h"
#include "chrome/browser/actor/tools/registry/tool_definition.h"
#include "chrome/browser/actor/tools/registry/tool_definition_builder.h"
#include "chrome/browser/actor/tools/registry/tool_schema_builder.h"
#include "chrome/browser/actor/tools/tab_management_tool_request.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/browser/actor/tools/tool_request_visitor_functor.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/tab_list/constants.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"

namespace actor {

namespace {

// Default description for the `open_url` tool.
constexpr std::string_view kOpenUrlToolDescription =
    "Opens a URL in the current tab or in a new tab.";

// Description for the `url` parameter of the `open_url` tool.
constexpr std::string_view kUrlParamDescription =
    "The complete URL to open (e.g. \"https://example.com\").";

// Description for the `new_tab` parameter of the `open_url` tool.
constexpr std::string_view kNewTabParamDescription =
    "Opens the URL in a new tab if true, otherwise opens the URL in the "
    "current tab.";

::ui::mojom::WindowOpenDisposition ToNewTabDisposition(
    OpenUrlToolRequest::TargetTab target_tab) {
  switch (target_tab) {
    case OpenUrlToolRequest::TargetTab::kNewForegroundTab:
      return ::ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    case OpenUrlToolRequest::TargetTab::kNewBackgroundTab:
      return ::ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
    case OpenUrlToolRequest::TargetTab::kExistingTab:
      NOTREACHED();
  }
}

class OpenUrlDispatcher : public CompositeToolDispatcher {
 public:
  OpenUrlDispatcher(ActorSurfaceHandle actor_surface_handle,
                    GURL url,
                    OpenUrlToolRequest::TargetTab target_tab,
                    bool skip_observation_delay,
                    std::string_view tool_name)
      : CompositeToolDispatcher(tool_name),
        actor_surface_handle_(actor_surface_handle),
        url_(std::move(url)),
        target_tab_(target_tab),
        skip_observation_delay_(skip_observation_delay) {}
  ~OpenUrlDispatcher() override = default;

 protected:
  // CompositeToolDispatcher:
  StepGenerators GetToolSequence() override {
    return DefineToolSequence(
        base::BindOnce(
            [](OpenUrlDispatcher* self, ToolDelegate&) -> StepResult {
              if (self->target_tab_ ==
                  OpenUrlToolRequest::TargetTab::kExistingTab) {
                return SkipStep();
              }

              // Validate the destination URL (and source surface, if provided)
              // before creating a tab so blocked URLs do not leave behind a
              // blank tab.
              return std::make_unique<DryRunToolRequestAdapter>(
                  std::make_unique<NavigateToolRequest>(
                      self->actor_surface_handle_, self->url_),
                  "OpenUrlValidate");
            },
            base::Unretained(this)),
        base::BindOnce(
            [](OpenUrlDispatcher* self, ToolDelegate& tool_delegate,
               const ToolResultWithLatencyInfo* prev_result) -> StepResult {
              if (self->target_tab_ ==
                  OpenUrlToolRequest::TargetTab::kExistingTab) {
                return SkipStep();
              }
              CHECK(prev_result);
              if (!prev_result->tool_result.Ok()) {
                return self->GetMergedResult();
              }

              BrowserWindowInterface* browser = self->GetBrowser(tool_delegate);
              auto create_tab = std::make_unique<CreateTabToolRequest>(
                  browser ? browser->GetSessionID().id()
                          : SessionID::InvalidValue().id(),
                  ToNewTabDisposition(self->target_tab_));
              create_tab->SetSkipObservationDelay(true);
              return create_tab;
            },
            base::Unretained(this)),
        base::BindOnce(
            [](OpenUrlDispatcher* self, ToolDelegate&,
               const ToolResultWithLatencyInfo* prev_result) -> StepResult {
              ActorSurfaceHandle target_surface = self->actor_surface_handle_;
              if (prev_result) {
                if (!prev_result->tool_result.Ok()) {
                  return self->GetMergedResult();
                }
                CHECK(prev_result->tool_result.data());
                const auto* create_tab_result =
                    prev_result->tool_result.data()->As<CreateTabToolResult>();
                target_surface =
                    ActorSurfaceHandle::From(create_tab_result->tab_handle);
                CHECK(!target_surface.is_null());
                self->created_surface_ = target_surface;
              }
              auto navigate = std::make_unique<NavigateToolRequest>(
                  target_surface, self->url_);
              navigate->SetSkipObservationDelay(self->skip_observation_delay_);
              return navigate;
            },
            base::Unretained(this)),
        base::BindOnce(
            [](OpenUrlDispatcher* self, ToolDelegate& tool_delegate,
               const ToolResultWithLatencyInfo* prev_result) -> StepResult {
              CHECK(prev_result);
              if (self->created_surface_.is_null() ||
                  prev_result->tool_result.Ok() ||
                  prev_result->tool_result.error()->code ==
                      mojom::ActionResultCode::kNavigateCommittedErrorPage) {
                return self->GetMergedResult();
              }

              if (tabs::TabInterface* created_tab =
                      self->created_surface_.GetTabHandle().Get()) {
                // Remove the temporary surface before closing so detach does
                // not trigger `ActorTask::OnActorSurfaceWillDetach` and stop
                // the task.
                tool_delegate.RemoveActorSurface(self->created_surface_);
                created_tab->Close();
              }

              if (self->target_tab_ !=
                      OpenUrlToolRequest::TargetTab::kNewForegroundTab ||
                  self->actor_surface_handle_.is_null()) {
                return self->GetMergedResult();
              }

              tabs::TabInterface* originating_tab =
                  self->actor_surface_handle_.GetTabHandle().Get();
              if (!originating_tab || originating_tab->IsActivated()) {
                return self->GetMergedResult();
              }

              BrowserWindowInterface* browser =
                  originating_tab->GetBrowserWindowInterface();
              TabListInterface* tab_list =
                  browser ? TabListInterface::From(browser) : nullptr;
              if (tab_list &&
                  tab_list->GetIndexOfTab(originating_tab->GetHandle()) !=
                      tab_list::kNoTabIndex) {
                tab_list->ActivateTab(originating_tab->GetHandle());
              }
              return self->GetMergedResult();
            },
            base::Unretained(this)));
  }

 private:
  BrowserWindowInterface* GetBrowser(ToolDelegate& tool_delegate) const {
    if (!actor_surface_handle_.is_null()) {
      tabs::TabInterface* tab = actor_surface_handle_.GetTabHandle().Get();
      return tab ? tab->GetBrowserWindowInterface() : nullptr;
    }
    ProfileBrowserCollection* collection =
        ProfileBrowserCollection::GetForProfile(&tool_delegate.GetProfile());
    return collection ? collection->FindTabbedBrowser() : nullptr;
  }

  const ActorSurfaceHandle actor_surface_handle_;
  const GURL url_;
  const OpenUrlToolRequest::TargetTab target_tab_;
  const bool skip_observation_delay_;
  ActorSurfaceHandle created_surface_;
};

}  // namespace

OpenUrlToolRequest::OpenUrlToolRequest(ActorSurfaceHandle actor_surface_handle,
                                       GURL url,
                                       TargetTab target_tab)
    : actor_surface_handle_(actor_surface_handle),
      url_(std::move(url)),
      target_tab_(target_tab) {
  CHECK(open_in_new_tab() || !actor_surface_handle_.is_null());
}

OpenUrlToolRequest::~OpenUrlToolRequest() = default;

OpenUrlToolRequest::OpenUrlToolRequest(const OpenUrlToolRequest&) = default;
OpenUrlToolRequest& OpenUrlToolRequest::operator=(const OpenUrlToolRequest&) =
    default;

// static
std::optional<ToolDefinition> OpenUrlToolRequest::GetToolDefinition() {
  return ToolDefinitionBuilder(ToolId::kOpenUrl, kModelFacingName,
                               kOpenUrlToolDescription)
      .SetToolParameterSchema(
          ToolSchemaBuilder()
              .AddStringProperty(kUrlParam, kUrlParamDescription,
                                 ToolSchemaBuilder::kFormatUri)
              .AddBooleanProperty(kNewTabParam, kNewTabParamDescription))
      .Build();
}

bool OpenUrlToolRequest::RequiresUrlCheckInCurrentTab() const {
  // This tool either navigates *away* from the current URL or opens a new tab;
  // it never acts within the current page.
  return false;
}

ToolRequest::CreateToolResult OpenUrlToolRequest::CreateTool(
    TaskId task_id,
    ToolDelegate& tool_delegate) const {
  NOTREACHED();
}

// static
std::unique_ptr<ExecutionEngineDispatcher> OpenUrlToolRequest::CreateDispatcher(
    ActorSurfaceHandle actor_surface_handle,
    GURL url,
    TargetTab target_tab,
    bool skip_observation_delay,
    std::string_view tool_name) {
  return std::make_unique<OpenUrlDispatcher>(actor_surface_handle,
                                             std::move(url), target_tab,
                                             skip_observation_delay, tool_name);
}

std::unique_ptr<ExecutionEngineDispatcher>
OpenUrlToolRequest::CreateDispatcher() const {
  return CreateDispatcher(GetActorSurfaceHandle(), url_, target_tab_,
                          ShouldSkipObservationDelay(), kName);
}

void OpenUrlToolRequest::Apply(ToolRequestVisitorFunctor& f) const {
  f.Apply(*this);
}

std::string_view OpenUrlToolRequest::Name() const {
  return kName;
}

bool OpenUrlToolRequest::ActsOnWebContents() const {
  return false;
}

ActorSurfaceHandle OpenUrlToolRequest::GetActorSurfaceHandle() const {
  return actor_surface_handle_;
}

GURL OpenUrlToolRequest::GetURLForJournal() const {
  if (ActorSurface* actor_surface = actor_surface_handle_.Get()) {
    return actor_surface->GetWebContents()->GetLastCommittedURL();
  }
  return ToolRequest::GetURLForJournal();
}

}  // namespace actor
