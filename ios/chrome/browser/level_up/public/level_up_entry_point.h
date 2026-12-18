// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_LEVEL_UP_PUBLIC_LEVEL_UP_ENTRY_POINT_H_
#define IOS_CHROME_BROWSER_LEVEL_UP_PUBLIC_LEVEL_UP_ENTRY_POINT_H_

// Entry points that can open the Level Up experience.
enum class LevelUpEntryPoint {
  // Promos Manager.
  kPromo,
  // Three-dot overflow menu.
  kOverflowMenu,
  // Magic Stack card.
  kMagicStack,
  // Task completion snackbar.
  kSnackbar,
};

#endif  // IOS_CHROME_BROWSER_LEVEL_UP_PUBLIC_LEVEL_UP_ENTRY_POINT_H_
