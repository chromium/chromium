// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/extension_commands_global_registry.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/lazy_instance.h"
#include "base/uuid.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/extensions/commands/command_service.h"
#include "chrome/browser/extensions/extension_keybinding_registry.h"
#include "components/prefs/pref_service.h"
#include "components/user_prefs/user_prefs.h"
#include "content/public/browser/browser_context.h"
#include "extensions/browser/pref_names.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension.h"
#include "ui/base/accelerators/command.h"
#include "ui/base/accelerators/global_accelerator_listener/global_accelerator_listener.h"

#if BUILDFLAG(IS_LINUX)
#include "content/public/browser/media_keys_listener_manager.h"
#endif

#if defined(USE_AURA) && !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "ui/aura/window.h"
#include "ui/aura/window_tree_host.h"
#include "ui/gfx/native_ui_types.h"
#endif

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {

namespace {

gfx::AcceleratedWidget GetAcceleratedWidgetForContext(
    content::BrowserContext* context) {
#if defined(USE_AURA) && !BUILDFLAG(IS_ANDROID)
  auto* profile = Profile::FromBrowserContext(context);
  if (!profile) {
    return gfx::kNullAcceleratedWidget;
  }

  BrowserWindowInterface* const browser =
      ProfileBrowserCollection::GetForProfile(
          Profile::FromBrowserContext(context))
          ->GetLastActiveBrowser();
  if (!browser || !browser->GetWindow()) {
    return gfx::kNullAcceleratedWidget;
  }

  auto* native_window = browser->GetWindow()->GetNativeWindow();
  if (!native_window || !native_window->GetHost()) {
    return gfx::kNullAcceleratedWidget;
  }

  return native_window->GetHost()->GetAcceleratedWidget();
#else
  return gfx::kNullAcceleratedWidget;
#endif  // defined(USE_AURA) && !BUILDFLAG(IS_ANDROID)
}

// Persists the state of the global accelerator listener in local state. The
// listener outlives local state, so local state is looked up on every access.
class LocalStateStore : public ui::GlobalAcceleratorListener::StateStore {
 public:
  LocalStateStore() = default;
  LocalStateStore(const LocalStateStore&) = delete;
  LocalStateStore& operator=(const LocalStateStore&) = delete;
  ~LocalStateStore() override = default;

  // ui::GlobalAcceleratorListener::StateStore:
  base::DictValue Load() override {
    PrefService* local_state = GetLocalState();
    if (!local_state) {
      return base::DictValue();
    }
    return local_state->GetDict(pref_names::kGlobalShortcutsPortalState)
        .Clone();
  }

  void Save(base::DictValue state) override {
    PrefService* local_state = GetLocalState();
    if (!local_state) {
      return;
    }
    local_state->SetDict(pref_names::kGlobalShortcutsPortalState,
                         std::move(state));
  }

 private:
  static PrefService* GetLocalState() {
    PrefService* local_state =
        g_browser_process ? g_browser_process->local_state() : nullptr;
    if (!local_state ||
        !local_state->FindPreference(pref_names::kGlobalShortcutsPortalState)) {
      return nullptr;
    }
    return local_state;
  }
};

}  // namespace

ExtensionCommandsGlobalRegistry::ExtensionCommandsGlobalRegistry(
    content::BrowserContext* context)
    : ExtensionKeybindingRegistry(context,
                                  /*tab_list_interface=*/nullptr,
                                  ExtensionKeybindingRegistry::ALL_EXTENSIONS),
      browser_context_(context),
      registry_for_active_window_(nullptr) {
  Init();
}

ExtensionCommandsGlobalRegistry::~ExtensionCommandsGlobalRegistry() {
  if (!global_accelerator_listener_used_) {
    return;
  }

  ui::GlobalAcceleratorListener* global_shortcut_listener =
      GetGlobalAcceleratorListener();
  if (!global_shortcut_listener) {
    return;
  }

  if (global_shortcut_listener->IsRegistrationHandledExternally()) {
    // Eagerly cancel callbacks so PruneStaleCommands() can clear them before
    // the WeakPtrFactory destructor runs.
    weak_ptr_factory_.InvalidateWeakPtrs();
    global_shortcut_listener->PruneStaleCommands();
  }

  if (!IsEventTargetsEmpty()) {
    // Resume GlobalShortcutListener before we clean up if the shortcut handling
    // is currently suspended.
    if (global_shortcut_listener->IsShortcutHandlingSuspended()) {
      global_shortcut_listener->SetShortcutHandlingSuspended(false);
    }

    global_shortcut_listener->UnregisterAccelerators(this);
  }
}

static base::LazyInstance<BrowserContextKeyedAPIFactory<
    ExtensionCommandsGlobalRegistry>>::DestructorAtExit
    g_extension_commands_global_registry_factory = LAZY_INSTANCE_INITIALIZER;

// static
BrowserContextKeyedAPIFactory<ExtensionCommandsGlobalRegistry>*
ExtensionCommandsGlobalRegistry::GetFactoryInstance() {
  return g_extension_commands_global_registry_factory.Pointer();
}

// static
ExtensionCommandsGlobalRegistry* ExtensionCommandsGlobalRegistry::Get(
    content::BrowserContext* context) {
  return BrowserContextKeyedAPIFactory<ExtensionCommandsGlobalRegistry>::Get(
      context);
}

ui::GlobalAcceleratorListener*
ExtensionCommandsGlobalRegistry::GetGlobalAcceleratorListener() const {
#if BUILDFLAG(IS_CHROMEOS)
  // Global extension commands are not supported on ChromeOS (see also
  // IsGlobalShortcutEnabled() in extensions_ui.cc). The ChromeOS
  // GlobalAcceleratorListener only exists for browser features, e.g. the Glic
  // hotkey, so don't use it for extension commands.
  return nullptr;
#else
  return ui::GlobalAcceleratorListener::GetInstance();
#endif
}

bool ExtensionCommandsGlobalRegistry::IsRegistered(
    const ui::Accelerator& accelerator) {
  return (registry_for_active_window() &&
          registry_for_active_window()->IsAcceleratorRegistered(accelerator)) ||
         IsAcceleratorRegistered(accelerator);
}

bool ExtensionCommandsGlobalRegistry::PopulateCommands(
    const Extension* extension,
    ui::CommandMap* commands) {
  auto* instance = GetGlobalAcceleratorListener();
  if (!instance) {
    return false;
  }
  global_accelerator_listener_used_ = true;

  extensions::CommandService* command_service =
      extensions::CommandService::Get(browser_context_);

  if (!instance->IsRegistrationHandledExternally()) {
    // Add all the active global keybindings, if any.
    return command_service->GetNamedCommands(
        extension->id(), extensions::CommandService::ACTIVE,
        extensions::CommandService::GLOBAL, commands);
  }

  // Send all commands, with the accelerators of non-global commands cleared
  // to prevent hijacking reserved shortcuts. The listener decides which
  // commands to register.
  ui::CommandMap all_commands;
  if (!command_service->GetNamedCommands(
          extension->id(), extensions::CommandService::ALL,
          extensions::CommandService::ANY_SCOPE, &all_commands)) {
    // The extension has no commands, e.g. because an update removed them, so
    // forget any shortcuts it had.
    ForgetCommands(instance, extension->id());
    return false;
  }

  ui::CommandMap& active_global_commands = *commands;
  active_global_commands.clear();
  // Do not check the return value. An empty map is expected if the extension
  // only has rejected global commands or regular non-global commands.
  command_service->GetNamedCommands(
      extension->id(), extensions::CommandService::ACTIVE,
      extensions::CommandService::GLOBAL, &active_global_commands);

  for (auto& cmd_pair : all_commands) {
    if (!active_global_commands.contains(cmd_pair.first)) {
      cmd_pair.second.set_accelerator(ui::Accelerator());
    }
  }

  EnsureStateStore(instance);
  instance->OnCommandsChanged(
      extension->id(), GetOrCreateProfileId(), all_commands,
      GetAcceleratedWidgetForContext(browser_context_),
      base::BindRepeating(&ExtensionCommandsGlobalRegistry::ExecuteCommand,
                          weak_ptr_factory_.GetWeakPtr()));

  return !active_global_commands.empty();
}

void ExtensionCommandsGlobalRegistry::OnExtensionUninstalled(
    content::BrowserContext* browser_context,
    const Extension* extension,
    UninstallReason reason) {
  auto* instance = GetGlobalAcceleratorListener();
  if (!instance || !instance->IsRegistrationHandledExternally()) {
    return;
  }
  ForgetCommands(instance, extension->id());
}

void ExtensionCommandsGlobalRegistry::EnsureStateStore(
    ui::GlobalAcceleratorListener* instance) {
  if (!state_store_set_) {
    state_store_set_ = true;
    instance->SetStateStore(std::make_unique<LocalStateStore>());
  }
}

void ExtensionCommandsGlobalRegistry::ForgetCommands(
    ui::GlobalAcceleratorListener* instance,
    const ExtensionId& extension_id) {
  PrefService* prefs = user_prefs::UserPrefs::Get(browser_context_);
  const std::string& profile_id =
      prefs->GetString(pref_names::kGlobalShortcutsUuid);
  if (profile_id.empty()) {
    // No commands have been registered for this profile.
    return;
  }
  // The persisted state must be loaded first so that it can be pruned.
  EnsureStateStore(instance);
  instance->OnAcceleratorGroupRemoved(extension_id, profile_id);
}

std::string ExtensionCommandsGlobalRegistry::GetOrCreateProfileId() {
  PrefService* prefs = user_prefs::UserPrefs::Get(browser_context_);
  std::string profile_id = prefs->GetString(pref_names::kGlobalShortcutsUuid);
  if (profile_id.empty()) {
    profile_id = base::Uuid::GenerateRandomV4().AsLowercaseString();
    prefs->SetString(pref_names::kGlobalShortcutsUuid, profile_id);
  }
  return profile_id;
}

bool ExtensionCommandsGlobalRegistry::RegisterAccelerator(
    const ui::Accelerator& accelerator,
    const ExtensionId& extension_id,
    const std::string& command_name) {
  auto* instance = GetGlobalAcceleratorListener();
  if (!instance) {
    return false;
  }
  if (instance->RegisterAccelerator(accelerator, this)) {
    return true;
  }
#if BUILDFLAG(IS_LINUX)
  // The desktop environment usually grabs media keys, and the shortcuts portal
  // never registers through this path. Fall back to receiving them from the
  // system media controls (MPRIS); see AddEventTarget().
  if (accelerator.IsMediaKey() &&
      content::MediaKeysListenerManager::IsMediaKeysListenerManagerEnabled()) {
    system_media_key_accelerators_.insert(accelerator);
    return true;
  }
#endif
  return false;
}

void ExtensionCommandsGlobalRegistry::UnregisterAccelerator(
    const ui::Accelerator& accelerator) {
#if BUILDFLAG(IS_LINUX)
  if (system_media_key_accelerators_.erase(accelerator)) {
    return;
  }
#endif
  auto* instance = GetGlobalAcceleratorListener();
  if (!instance) {
    return;
  }
  instance->UnregisterAccelerator(accelerator, this);
}

void ExtensionCommandsGlobalRegistry::OnShortcutHandlingSuspended(
    bool suspended) {
  auto* instance = GetGlobalAcceleratorListener();
  if (!instance) {
    return;
  }
  instance->SetShortcutHandlingSuspended(suspended);
  if (registry_for_active_window()) {
    registry_for_active_window()->SetShortcutHandlingSuspended(suspended);
  }
}

void ExtensionCommandsGlobalRegistry::OnKeyPressed(
    const ui::Accelerator& accelerator) {
  ExtensionKeybindingRegistry::NotifyEventTargets(accelerator);
}

void ExtensionCommandsGlobalRegistry::ExecuteCommand(
    const ExtensionId& extension_id,
    const std::string& command_id) {
  CommandExecuted(extension_id, command_id, ui::Accelerator());
}

}  // namespace extensions
