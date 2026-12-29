// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/extension_commands_global_registry.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/commands/command_service.h"
#include "chrome/browser/extensions/extension_keybinding_registry.h"
#include "chrome/browser/extensions/extension_service_test_base.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/uninstall_reason.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension_builder.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/command.h"
#include "ui/base/accelerators/global_accelerator_listener/global_accelerator_listener.h"

#if BUILDFLAG(IS_CHROMEOS)
#include <vector>

#include "ui/base/accelerators/global_accelerator_listener/global_accelerator_listener_chromeos.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {

namespace {

constexpr std::string_view kManifestWithoutCommands = R"(
            "manifest_version": 3,
            "version": "1")";
constexpr std::string_view kManifestWithRegularCommand = R"(
            "manifest_version": 3,
            "version": "1",
            "commands": {
              "regular_command": {
                "suggested_key": { "default": "Ctrl+Shift+2" },
                "description": "regular"
              }
            })";
constexpr std::string_view kManifestWithAlternateRegularCommand = R"(
            "manifest_version": 3,
            "version": "1",
            "commands": {
              "regular_command": {
                "suggested_key": { "default": "Ctrl+Shift+4" },
                "description": "regular"
              }
            })";
constexpr std::string_view kManifestWithUnsanitizedShortcuts = R"(
            "manifest_version": 3,
            "version": "1",
            "commands": {
              "legit_global_shortcut": {
                "suggested_key": { "default": "Ctrl+Shift+5" },
                "description": "legit global",
                "global": true
              },
              "legit_regular_shortcut": {
                "suggested_key": { "default": "Ctrl+Shift+6" },
                "description": "legit regular"
              },
              "hijack_ctrl_t": {
                "suggested_key": { "default": "Ctrl+T" },
                "description": "hijack",
                "global": true
              }
            })";
#if BUILDFLAG(IS_CHROMEOS)
constexpr std::string_view kManifestWithGlobalCommands = R"(
            "manifest_version": 3,
            "version": "1",
            "commands": {
              "global_command": {
                "suggested_key": { "default": "Ctrl+Shift+7" },
                "description": "global",
                "global": true
              },
              "global_media_key_command": {
                "suggested_key": { "default": "MediaPlayPause" },
                "description": "global media key",
                "global": true
              }
            })";
#endif  // BUILDFLAG(IS_CHROMEOS)

class FakeGlobalAcceleratorListener : public ui::GlobalAcceleratorListener {
 public:
  using ExecuteCommandCallback =
      base::RepeatingCallback<void(const std::string&, const std::string&)>;

  FakeGlobalAcceleratorListener() = default;
  FakeGlobalAcceleratorListener(const FakeGlobalAcceleratorListener&) = delete;
  FakeGlobalAcceleratorListener& operator=(
      const FakeGlobalAcceleratorListener&) = delete;
  ~FakeGlobalAcceleratorListener() override = default;

  // ui::GlobalAcceleratorListener:
  void StartListening() override {}

  void StopListening() override {}

  bool StartListeningForAccelerator(const ui::Accelerator&) override {
    return true;
  }

  void StopListeningForAccelerator(const ui::Accelerator&) override {}

  bool IsRegistrationHandledExternally() const override {
    return registration_handled_externally_;
  }

  void PruneStaleCommands() override {}

  void SetStateStore(std::unique_ptr<StateStore> store) override {
    ++set_state_store_count_;
    state_store_ = std::move(store);
  }

  void OnAcceleratorGroupRemoved(const std::string& accelerator_group_id,
                                 const std::string& profile_id) override {
    removed_groups_.emplace_back(accelerator_group_id, profile_id);
  }

  void OnCommandsChanged(const std::string& extension_id,
                         const std::string& profile_id,
                         const ui::CommandMap& commands,
                         gfx::AcceleratedWidget widget,
                         ExecuteCommandCallback execute_command) override {
    last_execute_command_callback_ = std::move(execute_command);
    last_commands_ = commands;
    last_profile_id_ = profile_id;
  }

  bool has_last_execute_command_callback() const {
    return !last_execute_command_callback_.is_null();
  }

  const ExecuteCommandCallback& last_execute_command_callback() const {
    return last_execute_command_callback_;
  }

  const ui::CommandMap& last_commands() const { return last_commands_; }

  void set_registration_handled_externally(bool value) {
    registration_handled_externally_ = value;
  }

  int set_state_store_count() const { return set_state_store_count_; }
  StateStore* state_store() { return state_store_.get(); }

  const std::vector<std::pair<std::string, std::string>>& removed_groups()
      const {
    return removed_groups_;
  }

  const std::string& last_profile_id() const { return last_profile_id_; }

 private:
  bool registration_handled_externally_ = false;
  int set_state_store_count_ = 0;
  std::unique_ptr<StateStore> state_store_;
  std::vector<std::pair<std::string, std::string>> removed_groups_;
  std::string last_profile_id_;
  ExecuteCommandCallback last_execute_command_callback_;
  ui::CommandMap last_commands_;
};

class FakeExtensionKeybindingRegistry : public ExtensionKeybindingRegistry {
 public:
  explicit FakeExtensionKeybindingRegistry(content::BrowserContext* context)
      : ExtensionKeybindingRegistry(
            context,
            /*tab_list_interface=*/nullptr,
            ExtensionKeybindingRegistry::ALL_EXTENSIONS) {}

  const std::vector<bool>& suspension_events() const {
    return suspension_events_;
  }

 protected:
  // ExtensionKeybindingRegistry:
  bool PopulateCommands(const Extension* extension,
                        ui::CommandMap* commands) override {
    return false;
  }

  bool RegisterAccelerator(const ui::Accelerator& accelerator,
                           const ExtensionId& extension_id,
                           const std::string& command_name) override {
    return false;
  }

  void OnShortcutHandlingSuspended(bool suspended) override {
    suspension_events_.push_back(suspended);
  }

 private:
  std::vector<bool> suspension_events_;
};

class TestExtensionCommandsGlobalRegistry
    : public ExtensionCommandsGlobalRegistry {
 public:
  TestExtensionCommandsGlobalRegistry(
      content::BrowserContext* context,
      ui::GlobalAcceleratorListener* global_shortcut_listener)
      : ExtensionCommandsGlobalRegistry(context),
        global_shortcut_listener_(global_shortcut_listener) {}

 protected:
  // ExtensionCommandsGlobalRegistry:
  ui::GlobalAcceleratorListener* GetGlobalAcceleratorListener() const override {
    return global_shortcut_listener_;
  }

  bool RegisterAccelerator(const ui::Accelerator& accelerator,
                           const ExtensionId& extension_id,
                           const std::string& command_name) override {
    return true;
  }

 private:
  raw_ptr<ui::GlobalAcceleratorListener> global_shortcut_listener_;
};

#if BUILDFLAG(IS_CHROMEOS)
// Stands in for Ash's AcceleratorControllerImpl, which becomes the delegate of
// the ChromeOS GlobalAcceleratorListener before the initial profile is created.
class ScopedFakeGlobalAcceleratorListenerChromeOSDelegate
    : public ui::GlobalAcceleratorListenerChromeOS::Delegate {
 public:
  ScopedFakeGlobalAcceleratorListenerChromeOSDelegate() {
    ui::GlobalAcceleratorListenerChromeOS::SetDelegate(this);
  }
  ScopedFakeGlobalAcceleratorListenerChromeOSDelegate(
      const ScopedFakeGlobalAcceleratorListenerChromeOSDelegate&) = delete;
  ScopedFakeGlobalAcceleratorListenerChromeOSDelegate& operator=(
      const ScopedFakeGlobalAcceleratorListenerChromeOSDelegate&) = delete;
  ~ScopedFakeGlobalAcceleratorListenerChromeOSDelegate() override {
    ui::GlobalAcceleratorListenerChromeOS::SetDelegate(nullptr);
  }

  // ui::GlobalAcceleratorListenerChromeOS::Delegate:
  void Register(const std::vector<ui::Accelerator>& accelerators,
                ui::AcceleratorTarget* target) override {
    registered_count_ += accelerators.size();
  }
  void Unregister(const ui::Accelerator& accelerator,
                  ui::AcceleratorTarget* target) override {}
  void UnregisterAll(ui::AcceleratorTarget* target) override {}
  bool IsReserved(const ui::Accelerator& accelerator) const override {
    return false;
  }
  bool IsRegistered(const ui::Accelerator& accelerator) const override {
    return false;
  }

  size_t registered_count() const { return registered_count_; }

 private:
  size_t registered_count_ = 0;
};
#endif  // BUILDFLAG(IS_CHROMEOS)

class ExtensionCommandsGlobalRegistryTest : public ExtensionServiceTestBase {
 public:
  void InitializeExtensionService(ExtensionServiceInitParams params) override {
    params.testing_factories.emplace_back(
        ExtensionCommandsGlobalRegistry::GetFactoryInstance(),
        base::BindRepeating(
            [](content::BrowserContext* context)
                -> std::unique_ptr<KeyedService> { return nullptr; }));
    ExtensionServiceTestBase::InitializeExtensionService(std::move(params));
  }

  void SetUp() override {
    ExtensionServiceTestBase::SetUp();
    InitializeEmptyExtensionService();
    RecreateRegistry(/*global_shortcut_listener=*/&listener_);
  }

  void TearDown() override {
    ResetRegistry();
    ExtensionServiceTestBase::TearDown();
  }

 protected:
  void ResetRegistry() {
    listener_.SetShortcutHandlingSuspended(false);
    // Unregister the directly-owned test registry instance.
    if (registry_) {
      listener_.UnregisterAccelerators(registry_.get());
    }
    registry_.reset();
  }

  void RecreateRegistry(
      ui::GlobalAcceleratorListener* global_shortcut_listener) {
    if (registry_) {
      ResetRegistry();
    }
    registry_ = std::make_unique<TestExtensionCommandsGlobalRegistry>(
        profile(), global_shortcut_listener);
  }

  scoped_refptr<const Extension> BuildAndEnableExtension(
      std::string_view id,
      const std::string& json) {
    auto extension = ExtensionBuilder("commands")
                         .SetID(std::string(id))
                         .AddJSON(json)
                         .Build();
    auto* extension_registry = ExtensionRegistry::Get(profile());
    if (!extension_registry) {
      ADD_FAILURE() << "ExtensionRegistry is null";
      return nullptr;
    }
    extension_registry->AddEnabled(extension);
    return extension;
  }

  void UpdateKeybindings(const Extension* extension) {
    auto* service = CommandService::Get(profile());
    ASSERT_TRUE(service);
    service->UpdateKeybindingsForTest(extension);
  }

  void EnableExternalHandlingAndUpdate(const Extension* extension) {
    listener_.set_registration_handled_externally(true);
    UpdateKeybindings(extension);
  }

  FakeGlobalAcceleratorListener& listener() { return listener_; }
  TestExtensionCommandsGlobalRegistry* registry() { return registry_.get(); }

 private:
  FakeGlobalAcceleratorListener listener_;
  std::unique_ptr<TestExtensionCommandsGlobalRegistry> registry_;
};

// Tests PopulateCommands/destructor early-return behavior when listener is
// unavailable.
TEST_F(ExtensionCommandsGlobalRegistryTest,
       NullListenerPopulateAndDestructorAreSafe) {
  RecreateRegistry(/*global_shortcut_listener=*/nullptr);

  auto extension =
      BuildAndEnableExtension("iiiiiiiiiiiiiiiiiiiiiiiiiiiiiiii",
                              std::string(kManifestWithRegularCommand));
  ASSERT_TRUE(extension);

  UpdateKeybindings(extension.get());
}

// Tests that suspending and resuming shortcut handling still updates the active
// window's registry when no global accelerator listener is available.
TEST_F(ExtensionCommandsGlobalRegistryTest,
       NullListenerStillSuspendsActiveWindowRegistry) {
  RecreateRegistry(/*global_shortcut_listener=*/nullptr);
  FakeExtensionKeybindingRegistry active_window_registry(profile());
  registry()->set_registry_for_active_window(&active_window_registry);

  registry()->SetShortcutHandlingSuspended(true);
  EXPECT_TRUE(registry()->shortcut_handling_suspended());
  EXPECT_TRUE(active_window_registry.shortcut_handling_suspended());

  registry()->SetShortcutHandlingSuspended(false);
  EXPECT_FALSE(registry()->shortcut_handling_suspended());
  EXPECT_FALSE(active_window_registry.shortcut_handling_suspended());
  EXPECT_THAT(active_window_registry.suspension_events(),
              testing::ElementsAre(true, false));

  registry()->set_registry_for_active_window(nullptr);
}

// Tests PopulateCommands callback is cancelled after registry destruction.
TEST_F(ExtensionCommandsGlobalRegistryTest,
       PopulateCommandsCallbackIsCancelledAfterRegistryDestruction) {
  auto extension = BuildAndEnableExtension(
      "hhhhhhhhhhhhhhhhhhhhhhhhhhhhhhhh",
      std::string(kManifestWithAlternateRegularCommand));
  ASSERT_TRUE(extension);

  EnableExternalHandlingAndUpdate(extension.get());

  ASSERT_TRUE(listener().has_last_execute_command_callback());
  auto execute_command = listener().last_execute_command_callback();
  EXPECT_FALSE(execute_command.IsCancelled());

  ResetRegistry();
  EXPECT_TRUE(execute_command.IsCancelled());
}

// Tests externally handled PopulateCommands returns false when no named
// commands exist.
TEST_F(ExtensionCommandsGlobalRegistryTest,
       PopulateCommandsExternallyHandledWithoutNamedCommandsReturnsFalse) {
  auto extension =
      BuildAndEnableExtension("jjjjjjjjjjjjjjjjjjjjjjjjjjjjjjjj",
                              std::string(kManifestWithoutCommands));
  ASSERT_TRUE(extension);

  EnableExternalHandlingAndUpdate(extension.get());

  EXPECT_FALSE(listener().has_last_execute_command_callback());
}

// Tests that PopulateCommands correctly sanitizes reserved shortcuts and
// regular shortcuts but still forwards all commands to the portal list
// when registration is handled externally.
TEST_F(ExtensionCommandsGlobalRegistryTest,
       PopulateCommandsExternallyHandledSanitizesShortcuts) {
  auto extension =
      BuildAndEnableExtension("abcdefghijklmnopabcdefghijklmnop",
                              std::string(kManifestWithUnsanitizedShortcuts));
  ASSERT_TRUE(extension);

  EnableExternalHandlingAndUpdate(extension.get());

  ASSERT_TRUE(listener().has_last_execute_command_callback());
  const ui::CommandMap& commands = listener().last_commands();

  // "legit_global_shortcut" should be present with its accelerator because
  // it's global and not reserved.
  auto it_legit_global = commands.find("legit_global_shortcut");
  ASSERT_NE(it_legit_global, commands.end());
  EXPECT_EQ(ui::VKEY_5, it_legit_global->second.accelerator().key_code());
#if BUILDFLAG(IS_MAC)
  EXPECT_TRUE(it_legit_global->second.accelerator().IsCmdDown());
#else
  EXPECT_TRUE(it_legit_global->second.accelerator().IsCtrlDown());
#endif
  EXPECT_TRUE(it_legit_global->second.accelerator().IsShiftDown());

  // "legit_regular_shortcut" should be present (for manual assignment) but its
  // accelerator must be cleared because it's not a global shortcut and
  // should not be suggested to the global portal.
  auto it_legit_regular = commands.find("legit_regular_shortcut");
  ASSERT_NE(it_legit_regular, commands.end());
  EXPECT_EQ(ui::VKEY_UNKNOWN,
            it_legit_regular->second.accelerator().key_code());

  // "hijack_ctrl_t" should be present (for manual assignment) but its
  // accelerator must be cleared because it's a reserved shortcut.
  auto it_hijack = commands.find("hijack_ctrl_t");
  ASSERT_NE(it_hijack, commands.end());
  EXPECT_EQ(ui::VKEY_UNKNOWN, it_hijack->second.accelerator().key_code());
}

// Tests that the listener is given a StateStore backed by local state once.
TEST_F(ExtensionCommandsGlobalRegistryTest, SetsStateStoreOnce) {
  auto extension1 =
      BuildAndEnableExtension("abcdefghijklmnopabcdefghijklmnop",
                              std::string(kManifestWithUnsanitizedShortcuts));
  ASSERT_TRUE(extension1);
  auto extension2 =
      BuildAndEnableExtension("hhhhhhhhhhhhhhhhhhhhhhhhhhhhhhhh",
                              std::string(kManifestWithRegularCommand));
  ASSERT_TRUE(extension2);

  EnableExternalHandlingAndUpdate(extension1.get());
  EnableExternalHandlingAndUpdate(extension2.get());
  EXPECT_EQ(listener().set_state_store_count(), 1);

  auto* store = listener().state_store();
  ASSERT_TRUE(store);
  base::DictValue state;
  state.Set("id", base::DictValue().Set("state", 1));
  store->Save(state.Clone());
  EXPECT_EQ(store->Load(), state);
}

// Tests that the listener is notified when an extension is uninstalled.
TEST_F(ExtensionCommandsGlobalRegistryTest, NotifiesListenerOfUninstall) {
  auto extension =
      BuildAndEnableExtension("abcdefghijklmnopabcdefghijklmnop",
                              std::string(kManifestWithUnsanitizedShortcuts));
  ASSERT_TRUE(extension);
  EnableExternalHandlingAndUpdate(extension.get());
  const std::string profile_id = listener().last_profile_id();
  ASSERT_FALSE(profile_id.empty());

  auto* extension_registry = ExtensionRegistry::Get(profile());
  ASSERT_TRUE(extension_registry->RemoveEnabled(extension->id()));
  extension_registry->TriggerOnUninstalled(extension.get(),
                                           UNINSTALL_REASON_FOR_TESTING);
  EXPECT_THAT(listener().removed_groups(),
              testing::ElementsAre(std::pair(extension->id(), profile_id)));
}

// Tests that the listener is notified when an update removes all of an
// extension's commands.
TEST_F(ExtensionCommandsGlobalRegistryTest, NotifiesListenerOfRemovedCommands) {
  constexpr std::string_view kId = "abcdefghijklmnopabcdefghijklmnop";
  auto extension = BuildAndEnableExtension(
      kId, std::string(kManifestWithUnsanitizedShortcuts));
  ASSERT_TRUE(extension);
  EnableExternalHandlingAndUpdate(extension.get());
  const std::string profile_id = listener().last_profile_id();
  ASSERT_FALSE(profile_id.empty());
  EXPECT_TRUE(listener().removed_groups().empty());

  auto* extension_registry = ExtensionRegistry::Get(profile());
  ASSERT_TRUE(extension_registry->RemoveEnabled(extension->id()));
  auto updated =
      BuildAndEnableExtension(kId, std::string(kManifestWithoutCommands));
  ASSERT_TRUE(updated);
  UpdateKeybindings(updated.get());
  extension_registry->TriggerOnLoaded(updated.get());
  EXPECT_THAT(listener().removed_groups(),
              testing::ElementsAre(std::pair(std::string(kId), profile_id)));
}

#if BUILDFLAG(IS_CHROMEOS)
// Tests that global commands aren't registered on ChromeOS, where they're not
// supported, even though a GlobalAcceleratorListener is available. Regression
// test for crbug.com/562134230: registering a global media key command while
// the initial profile was being created crashed because Ash's MediaClientImpl
// didn't exist yet.
TEST_F(ExtensionCommandsGlobalRegistryTest,
       GlobalCommandsAreNotRegisteredOnChromeOS) {
  ScopedFakeGlobalAcceleratorListenerChromeOSDelegate ash_delegate;

  // Use a registry with the default GlobalAcceleratorListener instead of the
  // fake one.
  ResetRegistry();
  auto registry = std::make_unique<ExtensionCommandsGlobalRegistry>(profile());

  auto extension =
      BuildAndEnableExtension("kkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkk",
                              std::string(kManifestWithGlobalCommands));
  ASSERT_TRUE(extension);
  UpdateKeybindings(extension.get());

  // The global commands are assigned their keybindings...
  ui::CommandMap global_commands;
  EXPECT_TRUE(CommandService::Get(profile())->GetNamedCommands(
      extension->id(), CommandService::ACTIVE, CommandService::GLOBAL,
      &global_commands));
  EXPECT_EQ(2u, global_commands.size());

  // ...but the keybindings aren't registered.
  EXPECT_FALSE(registry->IsAcceleratorRegistered(
      ui::Accelerator(ui::VKEY_7, ui::EF_CONTROL_DOWN | ui::EF_SHIFT_DOWN)));
  EXPECT_FALSE(registry->IsAcceleratorRegistered(
      ui::Accelerator(ui::VKEY_MEDIA_PLAY_PAUSE, ui::EF_NONE)));
  EXPECT_EQ(0u, ash_delegate.registered_count());
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace

}  // namespace extensions
