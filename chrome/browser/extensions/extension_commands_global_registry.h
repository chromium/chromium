// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_EXTENSION_COMMANDS_GLOBAL_REGISTRY_H_
#define CHROME_BROWSER_EXTENSIONS_EXTENSION_COMMANDS_GLOBAL_REGISTRY_H_

#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/extension_keybinding_registry.h"
#include "extensions/browser/browser_context_keyed_api_factory.h"
#include "extensions/buildflags/buildflags.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/global_accelerator_listener/global_accelerator_listener.h"

#if BUILDFLAG(IS_LINUX)
#include "base/containers/flat_set.h"
#endif

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace content {
class BrowserContext;
}

namespace extensions {
class Extension;

// ExtensionCommandsGlobalRegistry is a class that handles the cross-platform
// implementation of the global shortcut registration for the Extension Commands
// API).
// Note: It handles regular extension commands (not browserAction and pageAction
// popups, which are not bindable to global shortcuts). This class registers the
// accelerators on behalf of the extensions and routes the commands to them via
// the BrowserEventRouter.
class ExtensionCommandsGlobalRegistry
    : public BrowserContextKeyedAPI,
      public ExtensionKeybindingRegistry,
      public ui::GlobalAcceleratorListener::Observer {
 public:
  // BrowserContextKeyedAPI implementation.
  static BrowserContextKeyedAPIFactory<ExtensionCommandsGlobalRegistry>*
  GetFactoryInstance();

  // Convenience method to get the ExtensionCommandsGlobalRegistry for a
  // profile.
  static ExtensionCommandsGlobalRegistry* Get(content::BrowserContext* context);

  explicit ExtensionCommandsGlobalRegistry(content::BrowserContext* context);

  ExtensionCommandsGlobalRegistry(const ExtensionCommandsGlobalRegistry&) =
      delete;
  ExtensionCommandsGlobalRegistry& operator=(
      const ExtensionCommandsGlobalRegistry&) = delete;

  ~ExtensionCommandsGlobalRegistry() override;

  // Returns which non-global command registry is active (belonging to the
  // currently active window).
  ExtensionKeybindingRegistry* registry_for_active_window() {
    return registry_for_active_window_;
  }

  void set_registry_for_active_window(ExtensionKeybindingRegistry* registry) {
    registry_for_active_window_ = registry;
  }

  // Returns whether `accelerator` is registered on the registry for the active
  // window or on the global registry.
  bool IsRegistered(const ui::Accelerator& accelerator);

 protected:
  // Overridable in tests to inject a fake global accelerator listener.
  virtual ui::GlobalAcceleratorListener* GetGlobalAcceleratorListener() const;

 private:
  friend class BrowserContextKeyedAPIFactory<ExtensionCommandsGlobalRegistry>;

  // BrowserContextKeyedAPI implementation.
  static const char* service_name() {
    return "ExtensionCommandsGlobalRegistry";
  }
  static const bool kServiceRedirectedInIncognito = true;

  // Overridden from ExtensionKeybindingRegistry:
  bool PopulateCommands(const Extension* extension,
                        ui::CommandMap* commands) override;
  bool RegisterAccelerator(const ui::Accelerator& accelerator,
                           const ExtensionId& extension_id,
                           const std::string& command_name) override;
  void UnregisterAccelerator(const ui::Accelerator& accelerator) override;
  void OnShortcutHandlingSuspended(bool suspended) override;

  // Overridden from ExtensionRegistryObserver:
  void OnExtensionUninstalled(content::BrowserContext* browser_context,
                              const Extension* extension,
                              UninstallReason reason) override;

  // Returns the ID that distinguishes the global shortcuts of this profile
  // from those of other profiles, creating it if needed.
  std::string GetOrCreateProfileId();

  // Passes a StateStore to `instance` if this hasn't been done yet. Must be
  // called before passing commands to `instance`.
  void EnsureStateStore(ui::GlobalAcceleratorListener* instance);

  // Tells `instance` to forget the shortcuts of `extension_id` in this
  // profile, e.g. because the extension was uninstalled.
  void ForgetCommands(ui::GlobalAcceleratorListener* instance,
                      const ExtensionId& extension_id);

  // Called by the GlobalShortcutListener object when a shortcut this class has
  // registered for has been pressed.
  void OnKeyPressed(const ui::Accelerator& accelerator) override;
  void ExecuteCommand(const ExtensionId& extension_id,
                      const std::string& command_id) override;

  // Weak pointer to our browser context. Not owned by us.
  raw_ptr<content::BrowserContext> browser_context_;

  // The global commands registry not only keeps track of global commands
  // registered, but also of which non-global command registry is active
  // (belonging to the currently active window). Only valid for TOOLKIT_VIEWS
  // and NULL otherwise.
  raw_ptr<ExtensionKeybindingRegistry> registry_for_active_window_;

  // Whether a StateStore has been passed to the global accelerator listener.
  bool state_store_set_ = false;

  // Whether PopulateCommands() got a global accelerator listener. Commands
  // are only registered with the listener after that, so the destructor has
  // nothing to clean up otherwise. Getting the listener may create it, which
  // can start asynchronous work (e.g. D-Bus calls on Linux).
  bool global_accelerator_listener_used_ = false;

#if BUILDFLAG(IS_LINUX)
  // Media keys that the global accelerator listener could not register and
  // that are received from the system media controls (MPRIS) instead.
  base::flat_set<ui::Accelerator> system_media_key_accelerators_;
#endif

  // Must be last.
  base::WeakPtrFactory<ExtensionCommandsGlobalRegistry> weak_ptr_factory_{this};
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_EXTENSION_COMMANDS_GLOBAL_REGISTRY_H_
