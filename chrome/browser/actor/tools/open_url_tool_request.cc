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
#include "chrome/browser/actor/tools/tool_request_visitor_functor.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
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

class OpenUrlDispatcher : public CompositeToolDispatcher {
 public:
  OpenUrlDispatcher(ActorSurfaceHandle actor_surface_handle,
                    GURL url,
                    bool open_in_new_tab,
                    bool skip_observation_delay)
      : CompositeToolDispatcher(OpenUrlToolRequest::kName),
        actor_surface_handle_(actor_surface_handle),
        url_(std::move(url)),
        open_in_new_tab_(open_in_new_tab),
        skip_observation_delay_(skip_observation_delay) {}
  ~OpenUrlDispatcher() override = default;

 protected:
  // CompositeToolDispatcher:
  StepGenerators GetToolSequence() override {
    return DefineToolSequence(
        base::BindOnce(
            [](OpenUrlDispatcher* self, ToolDelegate&) -> StepResult {
              if (!self->open_in_new_tab_) {
                return SkipStep();
              }

              // Validate the destination URL and source surface before
              // creating a tab so blocked URLs do not leave behind a blank
              // tab.
              return std::make_unique<DryRunToolRequestAdapter>(
                  std::make_unique<NavigateToolRequest>(
                      self->actor_surface_handle_, self->url_),
                  "OpenUrlValidate");
            },
            base::Unretained(this)),
        base::BindOnce(
            [](OpenUrlDispatcher* self, ToolDelegate&,
               const ToolResultWithLatencyInfo* prev_result) -> StepResult {
              if (!self->open_in_new_tab_) {
                return SkipStep();
              }
              CHECK(prev_result);
              if (!prev_result->tool_result.Ok()) {
                return self->GetMergedResult();
              }

              BrowserWindowInterface* browser = self->GetBrowser();
              auto create_tab = std::make_unique<CreateTabToolRequest>(
                  browser ? browser->GetSessionID().id()
                          : SessionID::InvalidValue().id(),
                  ::ui::mojom::WindowOpenDisposition::kNewForegroundTab);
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
              }
              auto navigate = std::make_unique<NavigateToolRequest>(
                  target_surface, self->url_);
              navigate->SetSkipObservationDelay(self->skip_observation_delay_);
              return navigate;
            },
            base::Unretained(this)),
        base::BindOnce([](OpenUrlDispatcher* self, ToolDelegate&,
                          const ToolResultWithLatencyInfo*)
                           -> StepResult { return self->GetMergedResult(); },
                       base::Unretained(this)));
  }

 private:
  BrowserWindowInterface* GetBrowser() const {
    tabs::TabInterface* tab = actor_surface_handle_.GetTabHandle().Get();
    return tab ? tab->GetBrowserWindowInterface() : nullptr;
  }

  const ActorSurfaceHandle actor_surface_handle_;
  const GURL url_;
  const bool open_in_new_tab_;
  const bool skip_observation_delay_;
};

}  // namespace

OpenUrlToolRequest::OpenUrlToolRequest(ActorSurfaceHandle actor_surface_handle,
                                       GURL url,
                                       bool open_in_new_tab)
    : TabToolRequest(actor_surface_handle),
      url_(std::move(url)),
      open_in_new_tab_(open_in_new_tab) {}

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

std::unique_ptr<ExecutionEngineDispatcher>
OpenUrlToolRequest::CreateDispatcher() const {
  return std::make_unique<OpenUrlDispatcher>(GetActorSurfaceHandle(), url_,
                                             open_in_new_tab_,
                                             ShouldSkipObservationDelay());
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

}  // namespace actor
