// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_snackbar_manager.h"

#import <deque>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/task/sequenced_task_runner.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/shared/ui/util/identity_snackbar/identity_snackbar_utils.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Startup snackbar types managed by `GeminiContainerSnackbarManager`, presented
// in queue order.
enum class StartupSnackbarType {
  // Shown when the active Chrome account differs from the account that
  // triggered the Gemini invocation.
  kAccountMismatch,
  // Shown as "Page is loading" while active tab page context extraction is
  // still pending on opening invocation (requires an expanded container).
  kPageLoading,
};

}  // namespace

@implementation GeminiContainerSnackbarManager {
  // Browser associated with the container, used to build identity snackbars.
  raw_ptr<Browser> _browser;
  // Authentication service used to retrieve the primary identity.
  raw_ptr<AuthenticationService> _authService;
  // Startup snackbars waiting to be presented, in priority order.
  std::deque<StartupSnackbarType> _pendingSnackbars;
  // Whether a snackbar presented by this manager is currently displayed.
  BOOL _isShowingSnackbar;
  // Whether the Gemini container is currently expanded (not minimized).
  BOOL _isContainerExpanded;
  // Whether active tab page context extraction is currently pending
  // (`GeminiPageContextComputationState::kPending`).
  BOOL _isPageContextPending;
}

- (instancetype)initWithBrowser:(Browser*)browser
          authenticationService:(AuthenticationService*)authenticationService {
  CHECK(browser);
  CHECK(authenticationService);
  self = [super init];
  if (self) {
    _browser = browser;
    _authService = authenticationService;
  }
  return self;
}

#pragma mark - Public

- (void)showSnackbarsForStartupState:(GeminiStartupState*)startupState {
  if (!IsIOSGeminiBottomSheetMigrationEnabled()) {
    return;
  }

  // Clear only the previous invocation's queue while preserving live container
  // and page-context signals.
  _pendingSnackbars.clear();
  _isShowingSnackbar = NO;

  // `startupState` or `snackbarHandler` may be nil, and `_browser` /
  // `_authService` are cleared on `disconnect`.
  if (!startupState || !self.snackbarHandler || !_browser || !_authService) {
    return;
  }

  BOOL shouldEnqueueAccountMismatch = startupState.isMismatchedAccount;
  BOOL shouldEnqueuePageLoading =
      startupState.entryPoint ==
          gemini::EntryPoint::AppSwitcherAISummarization &&
      _isPageContextPending;

  // Enqueue order defines presentation priority: account mismatch must be shown
  // first so the user sees which account is active before any follow-up "Page
  // is loading" snackbar.
  if (shouldEnqueueAccountMismatch) {
    _pendingSnackbars.push_back(StartupSnackbarType::kAccountMismatch);
  }
  if (shouldEnqueuePageLoading) {
    _pendingSnackbars.push_back(StartupSnackbarType::kPageLoading);
  }
  [self tryPresentNextSnackbar];
}

- (void)setContainerExpanded:(BOOL)expanded {
  if (_isContainerExpanded == expanded) {
    return;
  }
  _isContainerExpanded = expanded;
  if (expanded) {
    [self tryPresentNextSnackbar];
  }
}

- (void)setPageContextPending:(BOOL)pending {
  if (_isPageContextPending == pending) {
    return;
  }
  _isPageContextPending = pending;
  if (!pending) {
    std::erase(_pendingSnackbars, StartupSnackbarType::kPageLoading);
  }
}

- (void)reset {
  _pendingSnackbars.clear();
  _isShowingSnackbar = NO;
  _isContainerExpanded = NO;
  _isPageContextPending = NO;
}

- (void)disconnect {
  [self reset];
  self.snackbarHandler = nil;
  _browser = nullptr;
  _authService = nullptr;
}

#pragma mark - Private

// Presents the next ready snackbar in `_pendingSnackbars` if none is currently
// showing.
- (void)tryPresentNextSnackbar {
  // `snackbarHandler` is a weak reference that may be cleared before
  // `disconnect`.
  if (_isShowingSnackbar || !self.snackbarHandler) {
    return;
  }

  for (auto it = _pendingSnackbars.begin(); it != _pendingSnackbars.end();) {
    StartupSnackbarType nextType = *it;
    if (nextType == StartupSnackbarType::kPageLoading &&
        !_isContainerExpanded) {
      // Leave `kPageLoading` queued until the container expands or page context
      // extraction finishes, without blocking other queued snackbars.
      ++it;
      continue;
    }
    it = _pendingSnackbars.erase(it);

    SnackbarMessage* message = [self createSnackbarMessageForType:nextType];
    if (!message) {
      continue;
    }

    __weak __typeof(self) weakSelf = self;
    message.completionHandler = ^(BOOL dismissedByUser) {
      [weakSelf didDismissSnackbar];
    };
    [self.snackbarHandler showSnackbarMessage:message];
    // Set after presenting so any synchronous dismissal callback from replacing
    // an already-visible snackbar does not clear this flag.
    _isShowingSnackbar = YES;
    return;
  }
}

// Builds the `SnackbarMessage` for `type`, or returns nil if unavailable (e.g.
// when no primary identity is signed in for an account mismatch snackbar).
- (SnackbarMessage*)createSnackbarMessageForType:(StartupSnackbarType)type {
  switch (type) {
    case StartupSnackbarType::kAccountMismatch: {
      CHECK(_authService);
      CHECK(_browser);
      id<SystemIdentity> identity = _authService->GetPrimaryIdentity();
      return identity ? CreateIdentitySnackbarMessage(identity, _browser.get())
                      : nil;
    }
    case StartupSnackbarType::kPageLoading:
      return [[SnackbarMessage alloc]
          initWithTitle:l10n_util::GetNSString(
                            IDS_IOS_GEMINI_PAGE_LOADING_SNACKBAR)];
  }
}

// Handles dismissal of the active startup snackbar and schedules presenting the
// next queued snackbar, if any.
- (void)didDismissSnackbar {
  if (!_isShowingSnackbar) {
    return;
  }
  _isShowingSnackbar = NO;
  if (_pendingSnackbars.empty()) {
    return;
  }
  // Defer presenting the next snackbar so `SnackbarCoordinator` finishes
  // dismissing the current one before presenting the follow-up.
  __weak __typeof(self) weakSelf = self;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](__typeof(self) strongSelf) {
                       [strongSelf tryPresentNextSnackbar];
                     },
                     weakSelf));
}

@end
