// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/guest_view/web_view/web_view_content_script_manager.h"

#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_details.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/guest_view/web_view/web_view_constants.h"
#include "extensions/browser/guest_view/web_view/web_view_renderer_state.h"
#include "extensions/browser/user_script_loader.h"
#include "extensions/browser/user_script_manager.h"
#include "extensions/common/mojom/host_id.mojom.h"

using content::BrowserThread;

namespace extensions {

WebViewContentScriptManager::WebViewContentScriptManager(
    content::BrowserContext* browser_context)
    : browser_context_(browser_context) {}

WebViewContentScriptManager::~WebViewContentScriptManager() {
}

WebViewContentScriptManager* WebViewContentScriptManager::Get(
    content::BrowserContext* browser_context) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  WebViewContentScriptManager* manager =
      static_cast<WebViewContentScriptManager*>(browser_context->GetUserData(
          webview::kWebViewContentScriptManagerKeyName));
  if (!manager) {
    manager = new WebViewContentScriptManager(browser_context);
    browser_context->SetUserData(webview::kWebViewContentScriptManagerKeyName,
                                 base::WrapUnique(manager));
  }
  return manager;
}

void WebViewContentScriptManager::AddContentScripts(
    int embedder_process_id,
    content::RenderFrameHost* render_frame_host,
    int view_instance_id,
    const mojom::HostID& host_id,
    UserScriptList scripts) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  if (scripts.empty()) {
    return;
  }

  GuestMapKey key(embedder_process_id, view_instance_id);
  if (auto host_it = webview_host_id_map_.find(key);
      host_it != webview_host_id_map_.end()) {
    CHECK(host_it->second == host_id);
  }

  UserScriptLoader* loader = ExtensionSystem::Get(browser_context_)
                                 ->user_script_manager()
                                 ->GetUserScriptLoaderByID(host_id);
  DCHECK(loader);
  webview_host_id_map_.try_emplace(key, host_id);

  std::set<std::string> ids_to_add;
  std::set<std::string> ids_to_delete;

  // Step 1: Update `guest_content_script_map_` with metadata-only copies.
  ContentScriptMap& map = guest_content_script_map_[key];
  for (const std::unique_ptr<UserScript>& script : scripts) {
    if (auto map_iter = map.find(script->name()); map_iter != map.end()) {
      DCHECK(!ids_to_add.contains(map_iter->second->id()));
      ids_to_delete.insert(map_iter->second->id());
      map.erase(map_iter);
    }
    map.emplace(script->name(), UserScript::CopyMetadataFrom(*script));
    ids_to_add.insert(script->id());
  }

  // Step 2: Synchronously update WebViewRendererState before queueing loads.
  if (!ids_to_delete.empty()) {
    WebViewRendererState::GetInstance()->RemoveContentScriptIDs(
        embedder_process_id, view_instance_id, ids_to_delete);
  }
  if (!ids_to_add.empty()) {
    WebViewRendererState::GetInstance()->AddContentScriptIDs(
        embedder_process_id, view_instance_id, ids_to_add);
  }

  // Step 3: Remove superseded scripts and add new scripts to the loader.
  if (!ids_to_delete.empty()) {
    pending_operation_count_++;
    loader->RemoveScripts(
        ids_to_delete,
        base::BindOnce(&WebViewContentScriptManager::OnScriptsUpdated,
                       weak_factory_.GetWeakPtr()));
  }

  pending_operation_count_++;
  loader->AddScripts(
      std::move(scripts), embedder_process_id,
      render_frame_host->GetRoutingID(),
      base::BindOnce(&WebViewContentScriptManager::OnScriptsUpdated,
                     weak_factory_.GetWeakPtr()));
}

void WebViewContentScriptManager::RemoveAllContentScriptsForWebView(
    int embedder_process_id,
    int view_instance_id) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  // Look up the host ID for the WebView.
  GuestMapKey key(embedder_process_id, view_instance_id);
  auto host_it = webview_host_id_map_.find(key);
  // If no entry exists, then this WebView has no content scripts.
  if (host_it == webview_host_id_map_.end()) {
    return;
  }

  // Move `host_id` and erase `host_it` before calling `RemoveContentScripts()`,
  // which also erases from `webview_host_id_map_` when the script map empties.
  mojom::HostID host_id = std::move(host_it->second);
  webview_host_id_map_.erase(host_it);

  // Remove all content scripts for the WebView.
  RemoveContentScripts(embedder_process_id, view_instance_id, host_id,
                       std::vector<std::string>());
}

void WebViewContentScriptManager::RemoveContentScripts(
    int embedder_process_id,
    int view_instance_id,
    const mojom::HostID& host_id,
    const std::vector<std::string>& script_name_list) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  GuestMapKey key(embedder_process_id, view_instance_id);
  auto script_map_iter = guest_content_script_map_.find(key);
  if (script_map_iter == guest_content_script_map_.end()) {
    return;
  }
  if (auto host_it = webview_host_id_map_.find(key);
      host_it != webview_host_id_map_.end()) {
    CHECK(host_it->second == host_id);
  }

  // We need to update WebViewRendererState.
  std::set<std::string> ids_to_delete;

  // Step 1: Remove content scripts from `map` and update
  // `guest_content_script_map_`.
  ContentScriptMap& map = script_map_iter->second;
  // If `script_name_list` is empty, remove all the content scripts added by
  // the guest; otherwise, remove the scripts in `script_name_list`.
  if (script_name_list.empty()) {
    for (const auto& [name, script] : map) {
      ids_to_delete.insert(script->id());
    }
    map.clear();
  } else {
    for (const std::string& name : script_name_list) {
      auto iter = map.find(name);
      if (iter == map.end()) {
        continue;
      }
      ids_to_delete.insert(iter->second->id());
      map.erase(iter);
    }
  }
  if (map.empty()) {
    guest_content_script_map_.erase(script_map_iter);
    webview_host_id_map_.erase(key);
  }

  if (ids_to_delete.empty()) {
    return;
  }

  // Step 2: Update WebViewRendererState before queueing loader removal.
  WebViewRendererState::GetInstance()->RemoveContentScriptIDs(
      embedder_process_id, view_instance_id, ids_to_delete);

  // Step 3: Remove content scripts from set.
  ExtensionSystem* extension_system = ExtensionSystem::Get(browser_context_);
  UserScriptManager* user_script_manager =
      extension_system ? extension_system->user_script_manager() : nullptr;
  if (!user_script_manager) {
    return;
  }
  if (host_id.type == mojom::HostID::HostType::kExtensions) {
    const ExtensionRegistry* registry =
        ExtensionRegistry::Get(browser_context_);
    if (!registry || !registry->enabled_extensions().Contains(host_id.id)) {
      return;
    }
  }
  UserScriptLoader* loader =
      user_script_manager->GetUserScriptLoaderByID(host_id);
  CHECK(loader);
  pending_operation_count_++;
  loader->RemoveScripts(
      ids_to_delete,
      base::BindOnce(&WebViewContentScriptManager::OnScriptsUpdated,
                     weak_factory_.GetWeakPtr()));
}

std::set<std::string> WebViewContentScriptManager::GetContentScriptIDSet(
    int embedder_process_id,
    int view_instance_id) const {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  std::set<std::string> ids;

  GuestMapKey key(embedder_process_id, view_instance_id);
  auto iter = guest_content_script_map_.find(key);
  if (iter == guest_content_script_map_.end()) {
    return ids;
  }
  for (const auto& [name, script] : iter->second) {
    ids.insert(script->id());
  }

  return ids;
}

std::vector<const UserScript*> WebViewContentScriptManager::GetContentScripts(
    int embedder_process_id,
    int view_instance_id) const {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  std::vector<const UserScript*> scripts;

  GuestMapKey key(embedder_process_id, view_instance_id);
  auto iter = guest_content_script_map_.find(key);
  if (iter == guest_content_script_map_.end()) {
    return scripts;
  }
  scripts.reserve(iter->second.size());
  for (const auto& [name, script] : iter->second) {
    scripts.push_back(script.get());
  }

  return scripts;
}

void WebViewContentScriptManager::SignalOnScriptsUpdated(
    base::OnceClosure callback) {
  if (pending_operation_count_ == 0) {
    std::move(callback).Run();
    return;
  }
  pending_scripts_loading_callbacks_.push_back(std::move(callback));
}

void WebViewContentScriptManager::OnScriptsUpdated(
    UserScriptLoader* loader,
    const std::optional<std::string>& error) {
  --pending_operation_count_;
  DCHECK_GE(pending_operation_count_, 0);
  RunCallbacksIfReady();
}

void WebViewContentScriptManager::RunCallbacksIfReady() {
  if (pending_operation_count_ > 0)
    return;
  for (auto& callback : pending_scripts_loading_callbacks_)
    std::move(callback).Run();
  pending_scripts_loading_callbacks_.clear();
}

}  // namespace extensions
