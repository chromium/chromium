// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_H_
#define CHROME_BROWSER_AGENTS_AGENT_H_

#include <string>
#include <vector>

#include "base/time/time.h"
#include "extensions/common/extension_id.h"
#include "ui/base/models/image_model.h"
#include "url/gurl.h"

namespace agents {

// Represents a single agent, backed by an extension.
struct Agent {
  // A conversation between the user and the agent.
  struct Conversation {
    enum class Status {
      // The agent is actively working.
      kOngoing,
      // The agent is blocked until the user responds.
      kNeedsHumanInput,
      // The agent completed the conversation.
      kFinished,
      // The agent stopped because of an error.
      kFailed,
    };

    Conversation();
    Conversation(const Conversation&);
    Conversation& operator=(const Conversation&);
    Conversation(Conversation&&);
    Conversation& operator=(Conversation&&);
    ~Conversation();

    friend bool operator==(const Conversation&, const Conversation&) = default;

    // Identifies the conversation among its agent's conversations. Chosen by
    // the agent.
    std::string id;
    // When the conversation last had activity, such as a new message.
    base::Time last_activity_time;
    std::u16string title;
    std::u16string subtitle;
    Status status = Status::kOngoing;
  };

  // An additional item shown in the agent's flyout menu.
  struct Shortcut {
    Shortcut();
    Shortcut(const Shortcut&);
    Shortcut& operator=(const Shortcut&);
    Shortcut(Shortcut&&);
    Shortcut& operator=(Shortcut&&);
    ~Shortcut();

    friend bool operator==(const Shortcut&, const Shortcut&) = default;

    // Identifies the shortcut among its agent's shortcuts. Chosen by the agent.
    std::string id;
    ui::ImageModel icon;
    std::u16string title;
  };

  // Returns the placeholder icon used while an agent's extension icon is
  // loading, or when the extension declares none.
  static ui::ImageModel GetPlaceholderIcon();

  explicit Agent(extensions::ExtensionId extension_id);
  Agent(const Agent&);
  Agent& operator=(const Agent&);
  Agent(Agent&&);
  Agent& operator=(Agent&&);
  ~Agent();

  extensions::ExtensionId extension_id;
  ui::ImageModel icon = GetPlaceholderIcon();
  std::u16string title;
  // The website opened when the user left-clicks the agent.
  GURL website_url;
  std::vector<Conversation> conversations;
  std::vector<Shortcut> shortcuts;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_H_
