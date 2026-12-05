// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_extension_config_provider.h"

#include <memory>

#include "chrome/browser/browser_process.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/extensions/extension_constants.h"
#include "content/public/browser/browser_context.h"
#include "extensions/browser/extension_config_map.h"
#include "extensions/browser/extension_config_map_factory.h"
#include "ui/base/webui/web_ui_util.h"

namespace contextual_tasks {

// static
void ContextualTasksExtensionConfigProvider::Register(
    content::BrowserContext* browser_context) {
  extensions::ExtensionConfigMapFactory::GetOrCreateForBrowserContext(
      browser_context)
      ->RegisterConfigProvider(
          std::make_unique<ContextualTasksExtensionConfigProvider>());
}

ContextualTasksExtensionConfigProvider::ContextualTasksExtensionConfigProvider()
    : ExtensionConfigProvider(extension_misc::kContextualTasksExtensionId) {}

ContextualTasksExtensionConfigProvider::
    ~ContextualTasksExtensionConfigProvider() = default;

bool ContextualTasksExtensionConfigProvider::ShouldReplaceI18nTemplates()
    const {
  return true;
}

base::DictValue ContextualTasksExtensionConfigProvider::GetLoadTimeData(
    content::BrowserContext& context) {
  base::DictValue dict = ContextualTasksUI::GetContextualTasksLoadTimeData(
      Profile::FromBrowserContext(&context));
  // Adds `fontfamily`, `fontsize`, `language`, `textdirection`, etc., which
  // `content::WebUIDataSource` adds on chrome://contextual-tasks.
  webui::SetLoadTimeDataDefaults(g_browser_process->GetApplicationLocale(),
                                 &dict);
  return dict;
}

bool ContextualTasksExtensionConfigProvider::IsJsErrorReportingEnabled() const {
  return true;
}

bool ContextualTasksExtensionConfigProvider::
    ShouldCrashOnJsErrorInDevelopmentBuild() const {
  return true;
}

bool ContextualTasksExtensionConfigProvider::IsUnboundedElementAllowed() const {
  return true;
}

}  // namespace contextual_tasks
