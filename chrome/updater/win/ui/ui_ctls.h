// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_UPDATER_WIN_UI_UI_CTLS_H_
#define CHROME_UPDATER_WIN_UI_UI_CTLS_H_

#include "chrome/updater/win/ui/progress_wnd.h"
#include "chrome/updater/win/ui/resources/resources.grh"
#include "chrome/updater/win/ui/ui.h"

namespace updater::ui {

inline constexpr ProgressWnd::ControlState ProgressWnd::ctls_[] = {
    {
        IDC_PROGRESS,
        {
            {{.is_visible = true},  // STATE_INIT
             {.is_visible = true},  // STATE_CHECKING_FOR_UPDATE
             {.is_visible = true},  // STATE_WAITING_TO_DOWNLOAD
             {.is_visible = true},  // STATE_DOWNLOADING
             {.is_visible = true},  // STATE_WAITING_TO_INSTALL
             {.is_visible = true},  // STATE_INSTALLING
             {},                    // STATE_PAUSED
             {},                    // STATE_COMPLETE_SUCCESS
             {},                    // STATE_COMPLETE_ERROR
             {},                    // STATE_COMPLETE_RESTART_BROWSER
             {},                    // STATE_COMPLETE_RESTART_ALL_BROWSERS
             {},                    // STATE_COMPLETE_REBOOT
             {}},                   // STATE_END
        },
    },
    {
        IDC_PAUSE_RESUME_TEXT,
        {
            {{},                    // STATE_INIT
             {},                    // STATE_CHECKING_FOR_UPDATE
             {},                    // STATE_WAITING_TO_DOWNLOAD
             {.is_enabled = true},  // STATE_DOWNLOADING
             {},                    // STATE_WAITING_TO_INSTALL
             {},                    // STATE_INSTALLING
             {.is_enabled = true},  // STATE_PAUSED
             {},                    // STATE_COMPLETE_SUCCESS
             {},                    // STATE_COMPLETE_ERROR
             {},                    // STATE_COMPLETE_RESTART_BROWSER
             {},                    // STATE_COMPLETE_RESTART_ALL_BROWSERS
             {},                    // STATE_COMPLETE_REBOOT
             {}},                   // STATE_END
        },
    },
    {
        IDC_INFO_TEXT,
        {
            {{},                    // STATE_INIT
             {},                    // STATE_CHECKING_FOR_UPDATE
             {},                    // STATE_WAITING_TO_DOWNLOAD
             {.is_enabled = true},  // STATE_DOWNLOADING
             {},                    // STATE_WAITING_TO_INSTALL
             {},                    // STATE_INSTALLING
             {},                    // STATE_PAUSED
             {},                    // STATE_COMPLETE_SUCCESS
             {},                    // STATE_COMPLETE_ERROR
             {},                    // STATE_COMPLETE_RESTART_BROWSER
             {},                    // STATE_COMPLETE_RESTART_ALL_BROWSERS
             {},                    // STATE_COMPLETE_REBOOT
             {}},                   // STATE_END
        },
    },
    {
        IDC_INSTALLER_STATE_TEXT,
        {
            {{.is_visible = true, .is_enabled = true},  // STATE_INIT
             {.is_visible = true,
              .is_enabled = true},  // STATE_CHECKING_FOR_UPDATE
             {.is_visible = true,
              .is_enabled = true},  // STATE_WAITING_TO_DOWNLOAD
             {.is_visible = true, .is_enabled = true},  // STATE_DOWNLOADING
             {.is_visible = true,
              .is_enabled = true},  // STATE_WAITING_TO_INSTALL
             {.is_visible = true, .is_enabled = true},  // STATE_INSTALLING
             {.is_visible = true, .is_enabled = true},  // STATE_PAUSED
             {},   // STATE_COMPLETE_SUCCESS
             {},   // STATE_COMPLETE_ERROR
             {},   // STATE_COMPLETE_RESTART_BROWSER
             {},   // STATE_COMPLETE_RESTART_ALL_BROWSERS
             {},   // STATE_COMPLETE_REBOOT
             {}},  // STATE_END
        },
    },
    {
        IDC_COMPLETE_TEXT,
        {
            {{},  // STATE_INIT
             {},  // STATE_CHECKING_FOR_UPDATE
             {},  // STATE_WAITING_TO_DOWNLOAD
             {},  // STATE_DOWNLOADING
             {},  // STATE_WAITING_TO_INSTALL
             {},  // STATE_INSTALLING
             {},  // STATE_PAUSED
             {.is_visible = true,
              .is_enabled = true},  // STATE_COMPLETE_SUCCESS
             {},                    // STATE_COMPLETE_ERROR
             {.is_visible = true,
              .is_enabled = true},  // STATE_COMPLETE_RESTART_BROWSER
             {.is_visible = true,
              .is_enabled = true},  // STATE_COMPLETE_RESTART_ALL_BROWSERS
             {.is_visible = true, .is_enabled = true},  // STATE_COMPLETE_REBOOT
             {}},                                       // STATE_END
        },
    },
    {
        IDC_ERROR_TEXT,
        {
            {{},  // STATE_INIT
             {},  // STATE_CHECKING_FOR_UPDATE
             {},  // STATE_WAITING_TO_DOWNLOAD
             {},  // STATE_DOWNLOADING
             {},  // STATE_WAITING_TO_INSTALL
             {},  // STATE_INSTALLING
             {},  // STATE_PAUSED
             {},  // STATE_COMPLETE_SUCCESS
             {.is_visible = true, .is_enabled = true},  // STATE_COMPLETE_ERROR
             {},   // STATE_COMPLETE_RESTART_BROWSER
             {},   // STATE_COMPLETE_RESTART_ALL_BROWSERS
             {},   // STATE_COMPLETE_REBOOT
             {}},  // STATE_END
        },
    },
    {
        IDC_ERROR_ILLUSTRATION,
        {
            {{},  // STATE_INIT
             {},  // STATE_CHECKING_FOR_UPDATE
             {},  // STATE_WAITING_TO_DOWNLOAD
             {},  // STATE_DOWNLOADING
             {},  // STATE_WAITING_TO_INSTALL
             {},  // STATE_INSTALLING
             {},  // STATE_PAUSED
             {},  // STATE_COMPLETE_SUCCESS
             {.is_visible = true, .is_enabled = true},  // STATE_COMPLETE_ERROR
             {},   // STATE_COMPLETE_RESTART_BROWSER
             {},   // STATE_COMPLETE_RESTART_ALL_BROWSERS
             {},   // STATE_COMPLETE_REBOOT
             {}},  // STATE_END
        },
    },
    {
        IDC_GET_HELP,
        {
            {{.is_button = true},  // STATE_INIT
             {.is_button = true},  // STATE_CHECKING_FOR_UPDATE
             {.is_button = true},  // STATE_WAITING_TO_DOWNLOAD
             {.is_button = true},  // STATE_DOWNLOADING
             {.is_button = true},  // STATE_WAITING_TO_INSTALL
             {.is_button = true},  // STATE_INSTALLING
             {.is_button = true},  // STATE_PAUSED
             {.is_button = true},  // STATE_COMPLETE_SUCCESS
             {.is_visible = true,
              .is_enabled = true,
              .is_button = true},   // STATE_COMPLETE_ERROR
             {.is_button = true},   // STATE_COMPLETE_RESTART_BROWSER
             {.is_button = true},   // STATE_COMPLETE_RESTART_ALL_BROWSERS
             {.is_button = true},   // STATE_COMPLETE_REBOOT
             {.is_button = true}},  // STATE_END
        },
    },
    {
        IDC_BUTTON1,
        {
            {{.is_button = true},  // STATE_INIT
             {.is_button = true},  // STATE_CHECKING_FOR_UPDATE
             {.is_button = true},  // STATE_WAITING_TO_DOWNLOAD
             {.is_button = true},  // STATE_DOWNLOADING
             {.is_button = true},  // STATE_WAITING_TO_INSTALL
             {.is_button = true},  // STATE_INSTALLING
             {.is_button = true},  // STATE_PAUSED
             {.is_button = true},  // STATE_COMPLETE_SUCCESS
             {.is_button = true},  // STATE_COMPLETE_ERROR
             {.is_visible = true,
              .is_enabled = true,
              .is_button = true,
              .is_default = true},  // STATE_COMPLETE_RESTART_BROWSER
             {.is_visible = true,
              .is_enabled = true,
              .is_button = true,
              .is_default = true},  // STATE_COMPLETE_RESTART_ALL_BROWSERS
             {.is_visible = true,
              .is_enabled = true,
              .is_button = true,
              .is_default = true},  // STATE_COMPLETE_REBOOT
             {.is_button = true}},  // STATE_END
        },
    },
    {
        IDC_BUTTON2,
        {
            {{.is_button = true},  // STATE_INIT
             {.is_button = true},  // STATE_CHECKING_FOR_UPDATE
             {.is_button = true},  // STATE_WAITING_TO_DOWNLOAD
             {.is_button = true},  // STATE_DOWNLOADING
             {.is_button = true},  // STATE_WAITING_TO_INSTALL
             {.is_button = true},  // STATE_INSTALLING
             {.is_button = true},  // STATE_PAUSED
             {.is_button = true},  // STATE_COMPLETE_SUCCESS
             {.is_button = true},  // STATE_COMPLETE_ERROR
             {.is_visible = true,
              .is_enabled = true,
              .is_button = true},  // STATE_COMPLETE_RESTART_BROWSER
             {.is_visible = true,
              .is_enabled = true,
              .is_button = true},  // STATE_COMPLETE_RESTART_ALL_BROWSERS
             {.is_visible = true,
              .is_enabled = true,
              .is_button = true},   // STATE_COMPLETE_REBOOT
             {.is_button = true}},  // STATE_END
        },
    },
    {
        IDC_CLOSE,
        {
            {{.is_button = true},  // STATE_INIT
             {.is_button = true},  // STATE_CHECKING_FOR_UPDATE
             {.is_button = true},  // STATE_WAITING_TO_DOWNLOAD
             {.is_button = true},  // STATE_DOWNLOADING
             {.is_button = true},  // STATE_WAITING_TO_INSTALL
             {.is_button = true},  // STATE_INSTALLING
             {.is_button = true},  // STATE_PAUSED
             {.is_visible = true,
              .is_enabled = true,
              .is_button = true,
              .is_default = true},  // STATE_COMPLETE_SUCCESS
             {.is_visible = true,
              .is_enabled = true,
              .is_button = true,
              .is_default = true},  // STATE_COMPLETE_ERROR
             {.is_button = true},   // STATE_COMPLETE_RESTART_BROWSER
             {.is_button = true},   // STATE_COMPLETE_RESTART_ALL_BROWSERS
             {.is_button = true},   // STATE_COMPLETE_REBOOT
             {.is_button = true}},  // STATE_END
        },
    },
    {
        IDC_APP_BITMAP,
        {
            {{.is_visible = true},   // STATE_INIT
             {.is_visible = true},   // STATE_CHECKING_FOR_UPDATE
             {.is_visible = true},   // STATE_WAITING_TO_DOWNLOAD
             {.is_visible = true},   // STATE_DOWNLOADING
             {.is_visible = true},   // STATE_WAITING_TO_INSTALL
             {.is_visible = true},   // STATE_INSTALLING
             {.is_visible = true},   // STATE_PAUSED
             {.is_visible = true},   // STATE_COMPLETE_SUCCESS
             {},                     // STATE_COMPLETE_ERROR
             {.is_visible = true},   // STATE_COMPLETE_RESTART_BROWSER
             {.is_visible = true},   // STATE_COMPLETE_RESTART_ALL_BROWSERS
             {.is_visible = true},   // STATE_COMPLETE_REBOOT
             {.is_visible = true}},  // STATE_END
        },
    },
};

}  // namespace updater::ui

#endif  // CHROME_UPDATER_WIN_UI_UI_CTLS_H_
