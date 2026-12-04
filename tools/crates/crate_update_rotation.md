# Chromium Rust crate update rotation

## Context

Chromium vendors over 300 third-party Rust crates under
`//third_party/rust/chromium_crates_io`. A weekly rotation
([go/chromium-crates-update-rotation](https://goto.google.com/chromium-crates-update-rotation))
keeps them up to date, usually by running the
[`create_update_cl.py`](create_update_cl.py) tool following the instructions in
[`create_update_cl.md`](create_update_cl.md).

Most of the mechanical work is done by a bot
([chrome-rust-crate-autoupdater@google.com](https://chromium-review.googlesource.com/q/owner:chrome-rust-crate-autoupdater@google.com)).
The bot runs every week. The gardener for the week owns that week's run: they
supervise the bot, review what it couldn't do cleanly, and land the CLs on
behalf of the bot with CQ+2.

This doc describes the rotation with the bot in place.

## How the bot works

### Schedule

The bot starts every Monday at 04:00 UTC (Sunday 20:00 US Pacific, Monday 12:00
Singapore). Uploads are usually done within 2 to 3 hours. It posts a summary and
action items in the rotation Chat space,
[Chromium Rust Crate Rotation](https://chat.google.com/room/AAQA9Yiu8Sw)
[Google-internal]. Join the space and turn on notifications for your week.
The bot only acts on Chat replies from gardeners whose accounts are listed in
the
[Chromium rotation](https://rotations.corp.google.com/rotation/5502504207384576)
[Google-internal]. New gardeners are added to the bot's allowlist by hand. Do
reach out to lukasza@chromium.org to join the rotation and request to be added
to the allowlist from jingyingqiu@google.com if the bot ignores your replies.

### What it does

The bot skips any crate that already has an open roll CL, by anyone, and lists
the blocking CL in the summary. For the rest it runs
`tools/crates/create_update_cl.py auto` for minor version updates, with the
usual 14-day minimum publish age, and chains crates whose diffs overlap into a
stack. Each roll goes up as a WIP CL with the `cratesio-autoupdate` hashtag, and
the bot starts a CQ dry run and checks it every 30 minutes for 12 hours after
the first upload.

When the script fails on a crate (patch conflict, unknown licence file,
`gnrt_config.toml` change, new transitive crate, a second epoch), the bot hands
it to an AI agent. The agent edits only the roll branch, and the bot does all
uploads.

A clean, CQ-green roll is sent for review straight away: the bot marks it ready
with
[chrome-third-party-rust-reviews@google.com](mailto:chrome-third-party-rust-reviews@google.com)
as reviewer, so an OWNER is assigned automatically. A roll that the agent
changed, or that adds a new crate, stays WIP until the gardener has looked at
it. Direct dependencies with a new major version are listed in the summary but
not rolled.

**The bot never votes CQ+2, submits, abandons, or replies to review comments.
Those stay with people.**

## The gardener's week

### Monday

Read the summary message in the Chat space. It has one line per crate:

* ✅ ready for review by third-party Rust crate owners
* 👀 needs the review of the current gardener
* ⏳ CQ still running
* ❌ CQ failed
* ⏭️ skipped because another CL is open
* ⚠️ parked because the bot couldn't finish it

For each 👀 item, open the CL and read the TL;DR in the item. It says what the
agent changed and what to look at (new crates, `unsafe`, `build.rs`, licence or
patch changes). If the CL looks right, reply `reviewed` in that item's thread
and the bot sends it to OWNERS. If not, upload a fix to the CL yourself, or
abandon it. For items that ask for a bug, file a crbug and reply
`bug <crbug URL>` (e.g. `bug https://crbug.com/123456789`) in the item's thread;
the bot records it and tries the crate again.

**If no summary has appeared by Monday 08:00 UTC, the run didn't happen.
Escalate ([see below](#escalation)) and, if needed, run the rotation by hand as
described in [`create_update_cl.md`](create_update_cl.md).**

### During the week

Watch the bot's CLs for review comments by human reviewers and answer them. When
a comment needs a code change, upload the fix to the CL yourself, because the
bot doesn't answer comments. Land CLs with CQ+2 once they have the required
approvals. The bot account isn't a committer, so Gerrit requires two Code-Review
+1s on its CLs.

For ❌ CLs, look at the failing tryjobs and re-run flaky builders. If the roll
itself is broken, fix it on the CL, or abandon it and file a bug.

Abandon a roll CL if a crate owner already landed the same update by hand.
This might not show up as a merge conflict, so check main instead: if the
crate's entry in
[`Cargo.lock`](https://source.chromium.org/chromium/chromium/src/+/main:third_party/rust/chromium_crates_io/Cargo.lock)
already has the version the CL rolls to, or a newer one, abandon the CL.

Go through the new major versions listed in the summary, following
["Checking for new major versions"](create_update_cl.md#checking-for-new-major-versions)
in `create_update_cl.md`.

### End of the week

Make sure every bot CL from your week is merged, abandoned, or handed to the
next gardener in the Chat space.

## Replying to the bot in Chat

Reply inside an item's thread; replies to the summary message aren't read. The
bot acts on two replies: `reviewed` sends the CL to OWNERS, and
`bug <crbug URL>` records the bug and retries the crate. Any other reply marks
the item as seen and isn't acted on. Replies from people who aren't on the
rotation are ignored ([see above](#schedule)).

## Escalation

For questions about a crate, a review, or the rotation process, post in the
[Cr₂O₃ chatroom](https://chat.google.com/room/AAAAk1UCFGg?cls=7)
[Google-internal], and tag jingyingqiu@google.com and lukasza@chromium.org.

**If a bot CL contains something suspicious, don't land it. Abandon it and
contact jingyingqiu@google.com directly; the bot can be stopped
and its account disabled.**

## Changes from the manual rotation

* You no longer run `create_update_cl.py auto` yourself on Monday. Running it
  as well creates duplicate CLs.
* New transitive crates no longer need an FYI email to
  [chrome-atls-discuss@google.com](mailto:chrome-atls-discuss@google.com).
* Review fixes go on the bot's CL. You don't need to re-upload the roll under
  your own account.
