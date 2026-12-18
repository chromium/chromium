// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SERVICES_APP_SERVICE_PUBLIC_CPP_APP_LAUNCH_PARAMS_H_
#define COMPONENTS_SERVICES_APP_SERVICE_PUBLIC_CPP_APP_LAUNCH_PARAMS_H_

#include <stdint.h>

#include <optional>
#include <string>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "components/services/app_service/public/cpp/intent.h"
#include "services/network/public/mojom/referrer_policy.mojom-shared.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/display/types/display_constants.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace apps {

struct AppLaunchParams {
  AppLaunchParams(const std::string& app_id,
                  LaunchContainer container,
                  ui::mojom::WindowOpenDisposition disposition,
                  apps::LaunchSource launch_source,
                  int64_t display_id = display::kInvalidDisplayId);

  AppLaunchParams(const std::string& app_id,
                  LaunchContainer container,
                  ui::mojom::WindowOpenDisposition disposition,
                  apps::LaunchSource launch_source,
                  int64_t display_id,
                  const std::vector<base::FilePath>& files,
                  const IntentPtr& intentPtr);

  AppLaunchParams(const std::string& app_id,
                  LaunchContainer container,
                  ui::mojom::WindowOpenDisposition disposition,
                  const GURL& override_url,
                  apps::LaunchSource launch_source,
                  int64_t display_id,
                  const std::vector<base::FilePath>& files,
                  const IntentPtr& intentPtr);

  AppLaunchParams(const AppLaunchParams&) = delete;
  AppLaunchParams& operator=(const AppLaunchParams&) = delete;
  AppLaunchParams(AppLaunchParams&&);
  AppLaunchParams& operator=(AppLaunchParams&&);

  ~AppLaunchParams();

  // The app to launch.
  std::string app_id;

  // An id that can be passed to an app when launched in order to support
  // multiple shelf items per app.
  std::string launch_id;

  // The container type to launch the application in.
  LaunchContainer container;

  // If container is TAB, this field controls how the tab is opened.
  // If container is WINDOW, NEW_WINDOW will force a new window to be opened.
  ui::mojom::WindowOpenDisposition disposition;

  // If non-empty, use override_url in place of the application's launch url.
  GURL override_url;

  // The id from the restore data to restore the browser window.
  int32_t restore_id = 0;

  // If non-empty, information from the command line may be passed on to the
  // application.
  base::CommandLine command_line;

  // If non-empty, the current directory from which any relative paths on the
  // command line should be expanded from.
  base::FilePath current_directory;

  // Record where the app is launched from for tracking purpose.
  // Different app may have their own enumeration of sources.
  apps::LaunchSource launch_source;

  // The id of the display from which the app is launched.
  // display::kInvalidDisplayId means that the default display for new windows
  // will be used. See `display::Screen` for details.
  int64_t display_id;

  // The files the application was launched with. Empty if the application was
  // not launched with files.
  std::vector<base::FilePath> launch_files;

  // The intent the application was launched with. Empty if the application was
  // not launched with intent.
  IntentPtr intent;

  // When a PWA is launched as a protocol handler, the protocol URL that we
  // should translate and then launch the PWA to. Null when it's not a protocol
  // handler launch.
  std::optional<GURL> protocol_handler_launch_url;

#if BUILDFLAG(IS_CHROMEOS)
  // Tells the publisher that this launch comes from a trusted source (say,
  // after the protocol handler disambiguation dialog shown to the user, etc)
  // and the publisher-specific pre-launch confirmations are not necessary. The
  // publisher is expected to take the respective action if this field is
  // specified.
  enum class ConfirmationDialogAction {
    // Instructs the publisher to skip launch confirmation for this launch.
    kForceSkip,
    // Instructs the publisher to skip launch confirmations permanently (for
    // this and subsequent launches of similar type).
    kPersistentlyForceSkip,
  };
  std::optional<ConfirmationDialogAction> confirmation_dialog_action;
#endif

  // Whether or not to have the resulting Browser be omitted from session
  // restore.
  bool omit_from_session_restore = false;

  // Whether the launch was triggered by a user gesture.
  bool from_user_gesture = true;

  // The origin of the initiator of the navigation, if any (e.g. when
  // launching an app from a link in the renderer context menu).
  std::optional<url::Origin> initiator_origin;

  // The referrer URL and policy for the navigation, if any.
  GURL referrer_url;
  network::mojom::ReferrerPolicy referrer_policy =
      network::mojom::ReferrerPolicy::kDefault;
};

}  // namespace apps

#endif  // COMPONENTS_SERVICES_APP_SERVICE_PUBLIC_CPP_APP_LAUNCH_PARAMS_H_
