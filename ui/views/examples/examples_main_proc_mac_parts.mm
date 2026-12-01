// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/examples_main_proc_mac_parts.h"

#import <Cocoa/Cocoa.h>

namespace {

NSMenu* BuildMainMenu() {
  NSMenu* main_menu = [[NSMenu alloc] initWithTitle:@""];

  NSMenuItem* app_menu_item = [[NSMenuItem alloc] initWithTitle:@""
                                                         action:nil
                                                  keyEquivalent:@""];
  NSMenu* app_menu = [[NSMenu alloc] initWithTitle:@""];
  NSString* app_name = NSProcessInfo.processInfo.processName;
  NSString* quit_title = [@"Quit " stringByAppendingString:app_name];
  [app_menu addItemWithTitle:quit_title
                      action:@selector(terminate:)
               keyEquivalent:@"q"];
  app_menu_item.submenu = app_menu;
  [main_menu addItem:app_menu_item];

  return main_menu;
}

}  // namespace

void ExamplesMainProcMacParts() {
  // This allows an unbundled program to get the input focus and have
  // an icon in the Dock.
  ProcessSerialNumber psn = {0, kCurrentProcess};
  TransformProcessType(&psn, kProcessTransformToForegroundApplication);

  NSApplication.sharedApplication.mainMenu = BuildMainMenu();
}
