// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_H_
#define CHROME_BROWSER_AGENTS_AGENT_H_

namespace agents {

// Represents a single agent. Currently an empty shell.
class Agent {
 public:
  Agent();
  Agent(const Agent&) = delete;
  Agent& operator=(const Agent&) = delete;
  ~Agent();
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_H_
