// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_EXTENSION_KEYBINDING_REGISTRY_H_
#define CHROME_BROWSER_EXTENSIONS_EXTENSION_KEYBINDING_REGISTRY_H_

#include <list>
#include <map>
#include <memory>
#include <string>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/commands/command_service.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_registry_observer.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension_id.h"
#include "ui/base/accelerators/media_keys_listener.h"

#if BUILDFLAG(IS_LINUX)
#include "base/containers/flat_set.h"
#include "ui/events/keycodes/keyboard_codes.h"
#endif

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

class TabListInterface;

namespace content {
class BrowserContext;
}

namespace ui {
class Accelerator;
}

namespace extensions {

class Extension;

// The ExtensionKeybindingRegistry is a class that handles the cross-platform
// logic for keyboard accelerators. See platform-specific implementations for
// implementation details for each platform.
class ExtensionKeybindingRegistry : public CommandService::Observer,
                                    public ExtensionRegistryObserver,
                                    public ui::MediaKeysListener::Delegate {
 public:
  enum ExtensionFilter {
    ALL_EXTENSIONS,
    PLATFORM_APPS_ONLY
  };

  // If `extension_filter` is not ALL_EXTENSIONS, only keybindings by
  // by extensions that match the filter will be registered.
  // `tab_list_interface` is the one for the connected browser window
  // instance. It must outlive this instance.
  ExtensionKeybindingRegistry(content::BrowserContext* context,
                              TabListInterface* tab_list_interface,
                              ExtensionFilter extension_filter);

  ExtensionKeybindingRegistry(const ExtensionKeybindingRegistry&) = delete;
  ExtensionKeybindingRegistry& operator=(const ExtensionKeybindingRegistry&) =
      delete;

  ~ExtensionKeybindingRegistry() override;

  static void EnsureAssociatedFactoryBuilt();

  // Enables/Disables general shortcut handling in Chrome.
  void SetShortcutHandlingSuspended(bool suspended);
  bool shortcut_handling_suspended() const {
    return shortcut_handling_suspended_;
  }

  // Check whether the specified `accelerator` has been registered.
  bool IsAcceleratorRegistered(const ui::Accelerator& accelerator) const;

 protected:
  // Add extension keybindings for the events defined by the `extension`.
  // `command_name` is optional, but if not blank then only the command
  // specified will be added.
  void AddExtensionKeybindings(const Extension* extension,
                               const std::string& command_name);
  // Remove extension bindings for `extension`. `command_name` is optional,
  // but if not blank then only the command specified will be removed.
  void RemoveExtensionKeybinding(
      const Extension* extension,
      const std::string& command_name);

  // Populates the commands for the extension. Returns whether the commands were
  // populated.
  virtual bool PopulateCommands(const Extension* extension,
                                ui::CommandMap* commands) = 0;

  // Overridden by platform specific implementations to provide additional
  // registration (which varies between platforms). Returns whether the
  // accelerator was registered.
  virtual bool RegisterAccelerator(const ui::Accelerator& accelerator,
                                   const ExtensionId& extension_id,
                                   const std::string& command_name) = 0;
  // Overridden by platform specific implementations to provide additional
  // unregistration (which varies between platforms).
  virtual void UnregisterAccelerator(const ui::Accelerator& accelerator) {}

  // Called when shortcut handling is suspended or resumed.
  virtual void OnShortcutHandlingSuspended(bool suspended) {}

  // Whether to ignore this command. Action related commands are currently
  // ignored by default assuming they are handled elsewhere, but it is
  // overridable.
  virtual bool ShouldIgnoreCommand(const std::string& command) const;

  // Returns whether commands may currently be dispatched to extensions.
  // Subclasses can override this to suppress dispatch while shortcuts are
  // disabled for the current window or session state.
  virtual bool CanDispatchCommands() const;

#if BUILDFLAG(IS_LINUX)
  // Whether to handle media keys that the system media controls (MPRIS)
  // report. These keys are not tied to a window, so registries for a single
  // window return true only while that window is active.
  virtual bool CanHandleSystemMediaKeys() const;
#endif

  // Make sure all extensions registered have keybindings added.
  void Init();

  // Fire event targets which the specified `accelerator` is binding with.
  // Returns true if we can find the appropriate event targets.
  bool NotifyEventTargets(const ui::Accelerator& accelerator);

  // Notifies appropriate parties that a command has been executed.
  void CommandExecuted(const ExtensionId& extension_id,
                       const std::string& command,
                       const ui::Accelerator& accelerator);

  // Add event target (extension_id, command name) to the target list of
  // `accelerator`. Note that only media keys can have more than one event
  // target.
  void AddEventTarget(const ui::Accelerator& accelerator,
                      const ExtensionId& extension_id,
                      const std::string& command_name);

  // Get the first event target by the given `accelerator`. For a valid
  // accelerator it should have only one event target, except for media keys.
  // Returns true if we can find it, `extension_id` and `command_name` will be
  // set to the right target; otherwise, false is returned and `extension_id`,
  // `command_name` are unchanged.
  bool GetFirstTarget(const ui::Accelerator& accelerator,
                      ExtensionId* extension_id,
                      std::string* command_name) const;

  // Returns true if the `event_targets_` is empty; otherwise returns false.
  bool IsEventTargetsEmpty() const;

  // Returns the BrowserContext for this registry.
  content::BrowserContext* browser_context() const { return browser_context_; }

 private:
  // extensions::CommandService::Observer:
  void OnExtensionCommandAdded(const ExtensionId& extension_id,
                               const std::string& command_name) override;
  void OnExtensionCommandRemoved(const ExtensionId& extension_id,
                                 const std::string& command_name) override;
  void OnCommandServiceDestroying() override;

  // ExtensionRegistryObserver implementation.
  void OnExtensionLoaded(content::BrowserContext* browser_context,
                         const Extension* extension) override;
  void OnExtensionUnloaded(content::BrowserContext* browser_context,
                           const Extension* extension,
                           UnloadedExtensionReason reason) override;

  // ui::MediaKeysListener::Delegate:
  void OnMediaKeysAccelerator(const ui::Accelerator& accelerator) override;

  // Returns true if the `extension` matches our extension filter.
  bool ExtensionMatchesFilter(const extensions::Extension* extension);

  // Execute commands for `accelerator`. If `extension_id` is empty, execute all
  // commands bound to `accelerator`, otherwise execute only commands bound by
  // the corresponding extension. Returns true if at least one command was
  // executed.
  bool ExecuteCommands(const ui::Accelerator& accelerator,
                       const ExtensionId& extension_id);

  // Returns true if any media keys are registered.
  bool IsListeningToAnyMediaKeys() const;

#if BUILDFLAG(IS_LINUX)
  // Stops receiving `key_code` (or all keys) from the
  // MediaKeysListenerManager.
  void StopWatchingSystemMediaKey(ui::KeyboardCode key_code);
  void StopWatchingAllSystemMediaKeys();
#endif

  void Shutdown();

  raw_ptr<content::BrowserContext> browser_context_;

  base::CallbackListSubscription shutdown_subscription_;

  const raw_ptr<TabListInterface> tab_list_interface_;

  // What extensions to register keybindings for.
  ExtensionFilter extension_filter_;

  // Maps an accelerator to a list of string pairs (extension id, command name)
  // for commands that have been registered. This keeps track of the targets for
  // the keybinding event (which named command to call in which extension). On
  // GTK this map contains registration for pageAction and browserAction
  // commands, whereas on other platforms it does not. Note that normal
  // accelerator (which isn't media keys) has only one target, while the media
  // keys can have more than one.
  typedef std::list<std::pair<ExtensionId, std::string>> TargetList;
  typedef std::map<ui::Accelerator, TargetList> EventTargets;
  EventTargets event_targets_;

  // Listen to extension load, unloaded notifications.
  base::ScopedObservation<ExtensionRegistry, ExtensionRegistryObserver>
      extension_registry_observation_{this};

  base::ScopedObservation<CommandService, CommandService::Observer>
      command_service_observation_{this};

  // Keeps track of whether shortcut handling is currently suspended. Shortcuts
  // are suspended briefly while capturing which shortcut to assign to an
  // extension command in the Config UI. If handling isn't suspended while
  // capturing then trying to assign Ctrl+F to a command would instead result
  // in the Find box opening.
  bool shortcut_handling_suspended_;

  // Listen for Media keys events.
  std::unique_ptr<ui::MediaKeysListener> media_keys_listener_;

#if BUILDFLAG(IS_LINUX)
  // Media keys this registry receives from the MediaKeysListenerManager.
  base::flat_set<ui::KeyboardCode> system_media_keys_;
#endif
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_EXTENSION_KEYBINDING_REGISTRY_H_
