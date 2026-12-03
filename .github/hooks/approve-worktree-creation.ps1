# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

$ErrorActionPreference = 'Stop'

# LINT.IfChange
$stdin = [IO.StreamReader]::new([Console]::OpenStandardInput())
$eventData = ConvertFrom-Json -InputObject $stdin.ReadToEnd()
$toolArguments = $eventData.toolArgs
if ($toolArguments -is [PSCustomObject]) {
    $toolArguments = $toolArguments.command
}
if ($toolArguments -isnot [string]) {
    $toolArguments = ConvertTo-Json -InputObject $toolArguments -Compress -Depth 100
}

if ($toolArguments -match '\bgit(?:\.exe)?\b[^\r\n;&|]*?\bworktree[ \t]+add\b') {
    @{
        permissionDecision = 'ask'
        permissionDecisionReason = (
            'This command may create a Git worktree, which can take ' +
            'a long time and use substantial disk space for Chromium. ' +
            'Allow it to run?'
        )
    } | ConvertTo-Json -Compress
} else {
    '{}'
}
# LINT.ThenChange(//.github/hooks/approve-worktree-creation.py)
