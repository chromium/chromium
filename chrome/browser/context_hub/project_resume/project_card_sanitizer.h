// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXT_HUB_PROJECT_RESUME_PROJECT_CARD_SANITIZER_H_
#define CHROME_BROWSER_CONTEXT_HUB_PROJECT_RESUME_PROJECT_CARD_SANITIZER_H_

#include <vector>

namespace personal_context::proto {
class ProjectCard;
class ProjectResumeResponse;
}  // namespace personal_context::proto

namespace context_hub {

// Returns the Project Resume cards of `response`, a response from the Context
// Memory Service, prepared for caching and display:
// - Text is trimmed of surrounding ASCII whitespace.
// - Cards without a title, and pending actions and highlights without text,
//   are dropped.
// - A source reference is kept only if it is a Gmail message, Drive file or
//   Chrome history entry with an HTTP(S) URL. A resource is dropped without
//   its reference, and only the first resource for each URL is kept.
// - Enum values that this client does not know become unspecified, scores are
//   clamped to [0, 1], and dates that are not calendar dates are cleared.
// - Each card gets an ID that no other returned card has.
std::vector<personal_context::proto::ProjectCard> SanitizeProjectCards(
    personal_context::proto::ProjectResumeResponse response);

}  // namespace context_hub

#endif  // CHROME_BROWSER_CONTEXT_HUB_PROJECT_RESUME_PROJECT_CARD_SANITIZER_H_
