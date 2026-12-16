# Copyright 2020 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

load("@chromium-luci//builders.star", "builder", "defaults")
load("@chromium-luci//consoles.star", "consoles")
load("@chromium-luci//swarming.star", swarming_lib = "swarming")
load("//lib/siso.star", "siso")

luci.bucket(
    name = "findit",
    bindings = [
        luci.binding(
            roles = "role/buildbucket.reader",
            groups = "googlers",
            users = "findit-builder@chops-service-accounts.iam.gserviceaccount.com",
        ),
        luci.binding(
            roles = "role/buildbucket.triggerer",
            users = [
                "luci-bisection-dev@appspot.gserviceaccount.com",
                "luci-bisection@appspot.gserviceaccount.com",
                "luci-scheduler@appspot.gserviceaccount.com",
            ],
        ),
        luci.binding(
            roles = "role/buildbucket.limitedTriggerer",
            groups = "findit-tryjob-access",
        ),
    ],
)

# Define the shadow bucket of `findit`.
luci.bucket(
    name = "findit.shadow",
    shadows = "findit",
    # Only the builds with allowed pool and service account can be created
    # in this bucket.
    constraints = luci.bucket_constraints(
        pools = ["luci.chromium.findit"],
        service_accounts = ["findit-builder@chops-service-accounts.iam.gserviceaccount.com"],
    ),
    bindings = [
        # for led permissions.
        luci.binding(
            roles = "role/buildbucket.creator",
            groups = "project-findit-owners",
        ),
    ],
    dynamic = True,
)

consoles.list_view(
    name = "findit",
)

# FindIt builders use a separate pool with a dedicated set of permissions.
swarming_lib.pool_realm(name = "pools/findit")

# Allow FindIt admins to run tasks directly to debug issues.
swarming_lib.task_triggerers(
    builder_realm = "findit",
    pool_realm = "pools/findit",
    groups = ["project-findit-owners"],
)

defaults.set(
    bucket = "findit",
    pool = "luci.chromium.findit",
    builderless = True,
    ssd = True,
    list_view = "findit",
    auto_builder_dimension = False,
    build_numbers = True,
    contact_team_email = "chops-luci-test@google.com",
    execution_timeout = 8 * time.hour,
    experiments = {
        "chromium_tests.resultdb_module": 100,
    },
    service_account = "findit-builder@chops-service-accounts.iam.gserviceaccount.com",
)

# Builders are defined in lexicographic order by name

# LUCI Bisection builder to verify a culprit (go/luci-bisection-design-doc).
builder(
    name = "gofindit-culprit-verification",
    description_html = "LUCI Bisection builder to verify a culprit revision.",
    executable = "recipe:gofindit/chromium/single_revision",
    siso_project = siso.project.DEFAULT_TRUSTED,
    siso_remote_jobs = siso.remote_jobs.DEFAULT,
)

# Builder to run a test for a single revision.
builder(
    name = "test-single-revision",
    description_html = "LUCI Bisection builder to run a test for a single revision.",
    executable = "recipe:gofindit/chromium/test_single_revision",
    siso_project = siso.project.DEFAULT_TRUSTED,
    siso_remote_jobs = siso.remote_jobs.DEFAULT,
)
