// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/filler_agents.h"

#include <utility>

#include "base/time/time.h"
#include "url/gurl.h"

namespace agents {

namespace {

Agent::Conversation MakeConversation(std::u16string title,
                                     std::u16string subtitle,
                                     Agent::Conversation::Status status,
                                     base::TimeDelta age) {
  Agent::Conversation conversation;
  conversation.date = base::Time::Now() - age;
  conversation.title = std::move(title);
  conversation.subtitle = std::move(subtitle);
  conversation.status = status;
  return conversation;
}

Agent::Shortcut MakeShortcut(std::u16string title) {
  Agent::Shortcut shortcut;
  shortcut.icon = Agent::GetPlaceholderIcon();
  shortcut.title = std::move(title);
  return shortcut;
}

}  // namespace

std::vector<Agent> CreateFillerAgents() {
  using Status = Agent::Conversation::Status;

  Agent agent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  agent.title = u"Filler agent";
  agent.website_url = GURL("https://www.example.com/");
  agent.conversations.push_back(
      MakeConversation(u"Plan my week", u"Needs your input to continue",
                       Status::kNeedsHumanInput, base::Minutes(5)));
  agent.conversations.push_back(
      MakeConversation(u"Research competitors", u"Compared 5 competitors",
                       Status::kOngoing, base::Hours(1)));
  agent.conversations.push_back(
      MakeConversation(u"Draft launch emails", u"Drafted 3 email options",
                       Status::kFinished, base::Days(2)));
  agent.shortcuts.push_back(MakeShortcut(u"Projects"));
  agent.shortcuts.push_back(MakeShortcut(u"Artifacts"));
  agent.shortcuts.push_back(MakeShortcut(u"Code"));

  std::vector<Agent> agents;
  agents.push_back(std::move(agent));
  return agents;
}

}  // namespace agents
