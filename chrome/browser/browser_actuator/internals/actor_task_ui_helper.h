// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_INTERNALS_ACTOR_TASK_UI_HELPER_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_INTERNALS_ACTOR_TASK_UI_HELPER_H_

class Profile;

namespace content {
class WebContents;
}  // namespace content

namespace browser_actuator {

// Returns whether the actor task UI can be shown for `profile` on this
// platform.
bool IsActorTaskUiSupported(Profile* profile);

// Shows or hides the actor task UI in the window that hosts `host_contents`.
// Does nothing if it is not supported, `host_contents` is null, or the window
// has no actor task UI.
void ShowActorTaskUi(content::WebContents* host_contents);
void HideActorTaskUi(content::WebContents* host_contents);

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_INTERNALS_ACTOR_TASK_UI_HELPER_H_
