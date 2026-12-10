// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"

#import "base/ios/crb_protocol_observers.h"
#import "base/memory/raw_ptr.h"

@interface TabGridStateObserverList
    : CRBProtocolObservers <TabGridStateObserving>
@end
@implementation TabGridStateObserverList
@end

@implementation TabGridState {
  TabGridStateObserverList* _observers;
  raw_ptr<const TabGroup, DanglingUntriaged> _visibleTabGroup;
}

- (instancetype)init {
  self = [super init];
  if (self) {
    _observers = [TabGridStateObserverList
        observersWithProtocol:@protocol(TabGridStateObserving)];
  }
  return self;
}

- (void)setMode:(TabGridMode)mode {
  if (_mode == mode) {
    return;
  }
  _mode = mode;
  [_observers tabGridStateModeDidChange:self];
}

- (void)setTabGridVisible:(BOOL)tabGridVisible {
  if (tabGridVisible == _tabGridVisible) {
    return;
  }
  _tabGridVisible = tabGridVisible;
  if (tabGridVisible) {
    [_observers willEnterTabGrid];
  } else {
    [_observers willExitTabGrid];
  }
}

- (void)setCurrentPage:(TabGridPage)currentPage {
  if (_currentPage == currentPage) {
    return;
  }
  _currentPage = currentPage;
  [_observers willChangePageTo:_currentPage];
}

- (void)setOriginPage:(TabGridPage)originPage {
  if (_originPage == originPage) {
    return;
  }
  _originPage = originPage;
}

- (const TabGroup*)visibleTabGroup {
  return _visibleTabGroup.get();
}

- (void)setVisibleTabGroup:(const TabGroup*)visibleTabGroup {
  if (_visibleTabGroup == visibleTabGroup) {
    return;
  }
  _visibleTabGroup = visibleTabGroup;
  if (visibleTabGroup) {
    [_observers willShowTabGroup:visibleTabGroup];
  } else {
    [_observers willHideTabGroup];
  }
}

- (void)setInactiveTabsVisible:(BOOL)inactiveTabsVisible {
  if (_inactiveTabsVisible == inactiveTabsVisible) {
    return;
  }
  _inactiveTabsVisible = inactiveTabsVisible;
  if (inactiveTabsVisible) {
    [_observers willShowInactiveTabs];
  } else {
    [_observers willHideInactiveTabs];
  }
}

- (void)addObserver:(id<TabGridStateObserving>)observer {
  [_observers addObserver:observer];
}

- (void)removeObserver:(id<TabGridStateObserving>)observer {
  [_observers removeObserver:observer];
}

@end
