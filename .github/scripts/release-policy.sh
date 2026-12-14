#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# This runs BEFORE any job that names a deployment environment. Referencing a
# missing environment directly could otherwise create an unprotected one.
set -euo pipefail
repo=zengyiqian2014-boop/mnOS
die() { echo "::error::$*" >&2; exit 1; }
api() { gh api "repos/$repo/$1"; }
[[ ${GITHUB_REPOSITORY:-} == "$repo" && ${GITHUB_REF:-} == refs/heads/main &&
   ${GITHUB_REF_PROTECTED:-} == true && ${GITHUB_SHA:-} =~ ^[0-9a-f]{40}$ ]] ||
    die 'Release jobs require the protected main branch in the owner repository.'
[[ ${GITHUB_WORKFLOW_REF:-} == "$repo"/.github/workflows/*@refs/heads/main ]] ||
    die 'Unexpected workflow identity.'
# The resource ref ends in /main, so remove the ref suffix before basename.
workflow=${GITHUB_WORKFLOW_REF%@refs/heads/main}
workflow=${workflow##*/}
case "$workflow:${GITHUB_EVENT_NAME:?}" in
    resources.yml:push|catalog.yml:workflow_run|catalog.yml:push)
        signing=true ;;
    publish-native-guest.yml:push|publish-native-guest.yml:workflow_run|\
    publish-native-guest.yml:workflow_dispatch|publish-native.yml:workflow_dispatch|\
    publish-native-verified.yml:workflow_dispatch|publish-verified.yml:workflow_dispatch|\
    publish-installer.yml:workflow_dispatch|publish-flavor.yml:workflow_dispatch|\
    native-desktop.yml:workflow_dispatch|native-camera.yml:workflow_dispatch|desktop.yml:workflow_dispatch)
        signing=false ;;
    *) die 'This event cannot publish or sign.' ;;
esac
[[ ${SIGNING:-false} == "$signing" ]] || die 'Incorrect release policy.'
api branches/main | jq -e --arg sha "$GITHUB_SHA" \
    '.protected == true and .name == "main" and .commit.sha == $sha' >/dev/null ||
    die 'The selected commit is no longer the protected main tip.'
check_environment() {
    local env=$1
    api "environments/$env" | jq -e --arg name "$env" '
        .name == $name and .can_admins_bypass == false and
        .deployment_branch_policy.custom_branch_policies == true and
        .deployment_branch_policy.protected_branches == false and
        any(.protection_rules[];
            .type == "required_reviewers" and .prevent_self_review == true and
            any(.reviewers[]; (.type == "User" or .type == "Team") and (.reviewer.id | numbers) > 0))
    ' >/dev/null || die "$env needs independent approval and no administrative bypass."
    api "environments/$env/deployment-branch-policies" | jq -e '
        .total_count == 1 and (.branch_policies | length) == 1 and
        .branch_policies[0].type == "branch" and .branch_policies[0].name == "main"
    ' >/dev/null || die "$env must allow only the main branch."
}
# Validate external build runs independently of any artifact they produce.
# Publisher-specific checks also bind each run to its workflow and evidence.
check_run() {
    local run=$1 sha=$2
    [[ $run =~ ^[1-9][0-9]*$ ]] || die 'Invalid run ID.'
    api "actions/runs/$run" | jq -e --arg sha "$sha" --arg repo "$repo" --arg id "$run" '
        (.id|tostring) == $id and .head_sha == $sha and .head_branch == "main" and
        .repository.full_name == $repo and .head_repository.full_name == $repo and
        (.event == "push" or .event == "workflow_dispatch") and
        .status == "completed" and .conclusion == "success"
    ' >/dev/null || die "Run $run is not a successful build of the approved source."
}
payload=${GITHUB_EVENT_PATH:?}
if [[ $GITHUB_EVENT_NAME == workflow_run ]]; then
    jq -e --arg repo "$repo" '
        .workflow_run | .status == "completed" and .conclusion == "success" and
        .head_branch == "main" and .head_repository.full_name == $repo and
        .repository.full_name == $repo and (.head_sha | test("^[0-9a-f]{40}$"))
    ' "$payload" >/dev/null || die 'Untrusted workflow_run.'
fi
if [[ $workflow == catalog.yml && $GITHUB_EVENT_NAME == workflow_run ]]; then
    jq -e --arg sha "$GITHUB_SHA" '
        .workflow_run | .head_sha == $sha and
        ((.path == ".github/workflows/resources.yml" and .event == "push") or
         (.path == ".github/workflows/publish-flavor.yml" and .event == "workflow_dispatch") or
         (.path == ".github/workflows/publish-native-guest.yml" and
           (.event == "workflow_dispatch" or .event == "push" or .event == "workflow_run")))
    ' "$payload" >/dev/null || die 'Unexpected catalog source workflow or revision.'
fi
if [[ $workflow == publish-native-guest.yml && $GITHUB_EVENT_NAME != workflow_dispatch ]]; then
    file=.github/native-release-request.json
    sha=$(jq -er '.source_sha | strings' "$file")
    [[ $sha =~ ^[0-9a-f]{40}$ ]] || die 'Invalid release request source.'
    # A request-only commit may follow a tested main revision.
    if [[ $sha != "$GITHUB_SHA" ]]; then
        api "commits/$GITHUB_SHA" | jq -e --arg base "$sha" --arg file "$file" '
            [.parents[].sha] == [$base] and [.files[].filename] == [$file]
        ' >/dev/null || die 'The release request also changed source files.'
    fi
    if [[ $GITHUB_EVENT_NAME == workflow_run ]]; then
        jq -e --arg sha "$sha" '.workflow_run.head_sha == $sha' "$payload" >/dev/null ||
            die 'The trigger is for a different source revision.'
    fi
    for field in build_run authentication_run session_run process_run; do
        check_run "$(jq -er --arg k "$field" '.[$k] | strings' "$file")" "$sha"
    done
elif [[ $GITHUB_EVENT_NAME == workflow_dispatch ]]; then
    runs=$(jq -ce '(.inputs // {}) | to_entries |
        map(select(.key | endswith("_run")) | .value | select(. != null and . != "")) |
        if all(.[]; type == "string" and test("^[1-9][0-9]*$")) then . else error("invalid run ID") end' "$payload")
    for run in $(jq -r '.[]' <<< "$runs"); do check_run "$run" "$GITHUB_SHA"; done
fi
check_environment mnos-release
if [[ $signing == true ]]; then check_environment mnos-signing; fi
echo "Release policy verified for $workflow at $GITHUB_SHA."
