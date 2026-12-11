// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// LINT.IfChange(GeminiWebOrigins)
// Exact Gemini Web origin allowlist for conversation binding and
// `glicPrivate.tabSharing.*` messaging/ports. Kept in sync with
// `glic::IsGeminiOrigin()`.
export const GEMINI_WEB_ORIGINS: ReadonlySet<string> = new Set<string>([
  'https://gemini.google.com',
  'https://gemini.corp.google.com',
  'https://gemini-autopush.corp.google.com',
  'https://gemini-preprod.corp.google.com',
  'https://gemini-staging.corp.google.com',
]);
// LINT.ThenChange(
//   //chrome/browser/glic/host/guest_util.cc:GeminiWebOrigins,
//   //chrome/browser/resources/glic/extension/manifest.json:GeminiWebOrigins,
//   //chrome/browser/resources/glic/extension/tab_picker.html:GeminiWebOrigins,
// )

export function isGeminiWebOrigin(origin: string): boolean {
  return GEMINI_WEB_ORIGINS.has(origin);
}
