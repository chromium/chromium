// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENT_PROVIDER_AGENT_PROVIDER_SERVICE_H_
#define CHROME_BROWSER_AGENT_PROVIDER_AGENT_PROVIDER_SERVICE_H_

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "base/types/expected.h"
#include "components/keyed_service/core/keyed_service.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_registry_observer.h"
#include "extensions/common/extension_id.h"

class Profile;

namespace content {
class BrowserContext;
}  // namespace content

namespace agent_provider {

// Browser-enumerated descriptor for an enabled agent provider extension,
// populated from static MV3 manifest metadata without waking service workers.
struct AgentDescriptor {
  AgentDescriptor();
  AgentDescriptor(const AgentDescriptor&);
  AgentDescriptor& operator=(const AgentDescriptor&);
  AgentDescriptor(AgentDescriptor&&) noexcept;
  AgentDescriptor& operator=(AgentDescriptor&&) noexcept;
  ~AgentDescriptor();

  extensions::ExtensionId extension_id;
  std::string name;
  std::string description;
};

enum class TaskStatus {
  kWorking,
  kCompleted,
  kFailed,
};

// Snapshot of a delegated agent task.
struct TaskRecord {
  TaskRecord();
  TaskRecord(const TaskRecord&);
  TaskRecord& operator=(const TaskRecord&);
  TaskRecord(TaskRecord&&) noexcept;
  TaskRecord& operator=(TaskRecord&&) noexcept;
  ~TaskRecord();

  std::string task_id;
  extensions::ExtensionId extension_id;
  std::string prompt;
  TaskStatus status = TaskStatus::kWorking;
  std::string response_text;
  std::string error_message;
};

// Event payload handed off to `AgentProviderAPI` for extension dispatch.
struct DispatchedMessage {
  DispatchedMessage();
  DispatchedMessage(const DispatchedMessage&);
  DispatchedMessage& operator=(const DispatchedMessage&);
  DispatchedMessage(DispatchedMessage&&) noexcept;
  DispatchedMessage& operator=(DispatchedMessage&&) noexcept;
  ~DispatchedMessage();

  std::string task_id;
  std::string prompt;
};

// Parameters for dispatching a prompt to an installed agent provider.
struct SendMessageRequest {
  SendMessageRequest();
  SendMessageRequest(const SendMessageRequest&) = delete;
  SendMessageRequest& operator=(const SendMessageRequest&) = delete;
  SendMessageRequest(SendMessageRequest&&) noexcept;
  SendMessageRequest& operator=(SendMessageRequest&&) noexcept;
  ~SendMessageRequest();

  extensions::ExtensionId extension_id;
  // Prompt or instruction text (must be non-empty).
  std::string prompt;
};

// Validated update input passed from `AgentProviderUpdateTaskFunction`.
struct TaskUpdateInput {
  TaskUpdateInput();
  TaskUpdateInput(const TaskUpdateInput&);
  TaskUpdateInput& operator=(const TaskUpdateInput&);
  TaskUpdateInput(TaskUpdateInput&&) noexcept;
  TaskUpdateInput& operator=(TaskUpdateInput&&) noexcept;
  ~TaskUpdateInput();

  std::string task_id;
  std::optional<std::string> text;
  std::optional<std::string> error;
};

// Profile-scoped broker between Chrome surfaces and installed
// `chrome.agentProvider` extensions.
class AgentProviderService : public KeyedService,
                             public extensions::ExtensionRegistryObserver {
 public:
  using SettleCallback = base::OnceCallback<void(const TaskRecord& record)>;

  class Observer : public base::CheckedObserver {
   public:
    virtual void OnMessageDispatched(
        const extensions::ExtensionId& extension_id,
        const DispatchedMessage& message) {}
  };

  static constexpr size_t kMaxActiveTasksPerExtension = 20;

  explicit AgentProviderService(Profile* profile);
  AgentProviderService(const AgentProviderService&) = delete;
  AgentProviderService& operator=(const AgentProviderService&) = delete;
  ~AgentProviderService() override;

  // KeyedService:
  void Shutdown() override;

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Enumerates enabled extensions holding the `"agentProvider"` permission
  // using static MV3 manifest metadata without waking service workers.
  std::vector<AgentDescriptor> GetRegisteredAgents() const;

  // Returns the descriptor for `extension_id` if enabled with the
  // `"agentProvider"` permission, or `std::nullopt`.
  std::optional<AgentDescriptor> GetAgent(
      const extensions::ExtensionId& extension_id) const;

  // Validates the target provider and prompt, mints a task ID, and notifies
  // `Observer::OnMessageDispatched`. Returns `task_id` or an error string.
  base::expected<std::string, std::string> SendMessage(
      SendMessageRequest request,
      SettleCallback settle_callback);

  // Records a completion or error update from `sender_ext_id` for
  // `input.task_id` and removes the settled task. Returns an error string if
  // the task does not exist for `sender_ext_id`.
  base::expected<void, std::string> OnTaskUpdated(
      const extensions::ExtensionId& sender_ext_id,
      TaskUpdateInput input);

  // extensions::ExtensionRegistryObserver:
  void OnExtensionUnloaded(content::BrowserContext* browser_context,
                           const extensions::Extension* extension,
                           extensions::UnloadedExtensionReason reason) override;

 private:
  struct ActiveTask {
    ActiveTask();
    ActiveTask(TaskRecord record, SettleCallback settle_callback);
    ActiveTask(ActiveTask&&) noexcept;
    ActiveTask& operator=(ActiveTask&&) noexcept;
    ~ActiveTask();

    TaskRecord record;
    SettleCallback settle_callback;
  };

  size_t CountActiveTasksForExtension(
      const extensions::ExtensionId& extension_id) const;

  const raw_ptr<Profile> profile_;
  base::ObserverList<Observer> observers_;
  base::ScopedObservation<extensions::ExtensionRegistry,
                          extensions::ExtensionRegistryObserver>
      registry_observation_{this};

  base::flat_map<std::string, ActiveTask> active_tasks_;
};

}  // namespace agent_provider

#endif  // CHROME_BROWSER_AGENT_PROVIDER_AGENT_PROVIDER_SERVICE_H_
