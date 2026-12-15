// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Details for a prompt dispatched from Chrome to an agent provider extension.
dictionary SendMessageDetails {
  // Browser-minted identifier for the delegated task.
  required DOMString taskId;

  // Prompt or instruction text delegated to the agent.
  required DOMString prompt;
};

callback OnSendMessageListener = undefined (SendMessageDetails details);

interface OnSendMessageEvent : ExtensionEvent {
  static undefined addListener(OnSendMessageListener listener);
  static undefined removeListener(OnSendMessageListener listener);
  static boolean hasListener(OnSendMessageListener listener);
};

// Result reported by an agent provider extension for a delegated task.
dictionary TaskUpdate {
  // Identifies the delegated task. Must be non-empty, at most 256
  // characters, and match a task owned by the calling extension.
  required DOMString taskId;

  // Response text produced for the task. Must be at most 65536 characters.
  DOMString text;

  // Non-empty error message if the task failed. Must be at most 1024
  // characters.
  DOMString error;
};

// Experimental API allowing extensions to register as agent providers and
// receive browser-delegated tasks.
[implemented_in="chrome/browser/extensions/api/agent_provider/agent_provider_api.h"]
interface AgentProvider {
  // Reports a result or failure for a browser-delegated task.
  // |update|: Task result payload. At least one of <code>text</code> or
  // <code>error</code> must be provided.
  // |Returns|: Resolves once the task update has been recorded.
  static Promise<undefined> updateTask(TaskUpdate update);

  // Fired when Chrome delegates a prompt to this agent provider extension.
  // Only the target extension receives the event.
  static attribute OnSendMessageEvent onSendMessage;
};

partial interface Browser {
  static attribute AgentProvider agentProvider;
};
