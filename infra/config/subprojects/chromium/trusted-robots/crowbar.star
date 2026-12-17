# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Definitions of Crowbar builders in the chromium.trusted-robots builder group."""

load("@chromium-luci//builders.star", "os")
load("@chromium-luci//ci.star", "ci")
load("@chromium-luci//consoles.star", "consoles")

def crowbar_ci_builder(*, crowbar_role, **kwargs):
    return ci.builder(
        executable = "recipe:chromium/crowbar",
        # TODO(b/464370790): Enable poller / routine schedules after verifying
        # end-to-end functionality.
        schedule = "triggered",
        triggered_by = [],
        builderless = False,
        cores = None,
        os = os.LINUX_ANY,
        console_view_entry = consoles.console_view_entry(
            console_view = "chromium.trusted-robots",
            category = "crowbar",
        ),
        contact_team_email = "chops-security-core@google.com",
        execution_timeout = 3 * time.hour,
        properties = {
            "crowbar_role": crowbar_role,
        },
        service_account = "chromium-roller@chops-crowbar.iam.gserviceaccount.com",
        shadow_pool = None,
        shadow_service_account = None,
        **kwargs
    )

crowbar_ci_builder(
    name = "crowbar-builder-linux-amd64",
    description_html = "Builds Crowbar packages and reconciles checked-in third-party code on chromium/src.",
    crowbar_role = "ROLE_CI_BUILDER",
)

crowbar_ci_builder(
    name = "crowbar-resolver-linux-amd64",
    description_html = "Resolves latest upstream releases of Crowbar packages on chromium/src.",
    crowbar_role = "ROLE_CI_RESOLVER",
)

crowbar_ci_builder(
    name = "crowbar-promoter-linux-amd64",
    description_html = "Promotes mature upstreams of Crowbar packages on chromium/src.",
    crowbar_role = "ROLE_CI_PROMOTER",
)
