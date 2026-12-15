#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Local fixtures only. No GitHub credentials, network or deployments.
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
unset GITHUB_TOKEN GH_TOKEN
export PATH="$tmp:$PATH" GITHUB_EVENT_PATH="$tmp/dispatch.json"
export GITHUB_REPOSITORY=zengyiqian2014-boop/mnOS GITHUB_REF=refs/heads/main GITHUB_REF_PROTECTED=true
export GITHUB_SHA=54bffc02650d3baa1fc6be004c217ae9751ae8a8 SIGNING=false
export GITHUB_EVENT_NAME=workflow_dispatch
wf() { export GITHUB_WORKFLOW_REF="$GITHUB_REPOSITORY/.github/workflows/$1.yml@refs/heads/main"; }
wf publish-flavor
printf '%s\n' '{"inputs":{"build_run":"73","authentication_run":"74","release_tag":"v1.0-full-preview.1"}}' > "$GITHUB_EVENT_PATH"
cat > "$tmp/gh" <<'MOCK'
#!/bin/bash
set -eu
[[ $1 == api && $2 == repos/zengyiqian2014-boop/mnOS/* ]]
route=${2#repos/zengyiqian2014-boop/mnOS/}
case "$route" in
    branches/main) printf '{"name":"main","protected":%s,"commit":{"sha":"%s"}}\n' "${PROTECTED:-true}" "${TIP:-$GITHUB_SHA}" ;;
    actions/runs/*)
        printf '{"id":%s,"head_sha":"%s","head_branch":"%s","repository":{"full_name":"%s"},"head_repository":{"full_name":"%s"},"event":"%s","status":"completed","conclusion":"%s"}\n' \
          "${route##*/}" "${SOURCE:-$GITHUB_SHA}" "${BRANCH:-main}" "$GITHUB_REPOSITORY" "${OWNER:-$GITHUB_REPOSITORY}" "${EVENT:-push}" "${RESULT:-success}" ;;
    environments/*/deployment-branch-policies)
        printf '{"total_count":%s,"branch_policies":[{"type":"%s","name":"%s"}]}\n' "${COUNT:-1}" "${TYPE:-branch}" "${POLICY:-main}" ;;
    environments/*)
        name=${route##*/}
        if [[ $name == "${ABSENT:-}" ]]; then exit 1; fi
        printf '{"name":"%s","can_admins_bypass":%s,"deployment_branch_policy":{"custom_branch_policies":true,"protected_branches":false},"protection_rules":[{"type":"required_reviewers","prevent_self_review":%s,"reviewers":%s}]}\n' \
          "$name" "${BYPASS:-false}" "${PREVENT_SELF:-true}" "$REVIEWERS" ;;
    *) exit 1 ;;
esac
MOCK
chmod 700 "$tmp/gh"
export REVIEWERS='[{"type":"User","reviewer":{"id":7}}]'
count=0
allow() {
    bash .github/scripts/release-policy.sh >/dev/null
    count=$((count+1))
}
deny() {
    if env "$@" bash .github/scripts/release-policy.sh >/dev/null 2>&1; then
        echo "Rejected policy unexpectedly allowed at test $((count+1))" >&2; exit 1
    fi
    count=$((count+1))
}
allow
deny GITHUB_REPOSITORY=other/mnOS
deny GITHUB_REF=refs/heads/work
deny GITHUB_REF_PROTECTED=false
deny GITHUB_WORKFLOW_REF="$GITHUB_REPOSITORY/.github/workflows/other.yml@refs/heads/main"
deny GITHUB_EVENT_NAME=pull_request
deny PROTECTED=false
deny TIP=other
deny SOURCE=other
deny OWNER=other/mnOS
deny BRANCH=work
deny EVENT=pull_request
deny RESULT=failure
deny ABSENT=mnos-release
deny PREVENT_SELF=false
deny REVIEWERS='[]'
deny BYPASS=true
deny POLICY='*'
deny TYPE=tag
deny COUNT=2
deny SIGNING=true
wf resources
deny SIGNING=true
export SIGNING=true GITHUB_EVENT_NAME=push
allow
deny ABSENT=mnos-signing
wf catalog
deny GITHUB_EVENT_NAME=workflow_dispatch
export GITHUB_EVENT_NAME=workflow_run
jq -n --arg repo "$GITHUB_REPOSITORY" --arg sha "$GITHUB_SHA" \
    '{workflow_run:{status:"completed",conclusion:"success",event:"push",path:".github/workflows/resources.yml",
      repository:{full_name:$repo},head_repository:{full_name:$repo},head_sha:$sha,head_branch:"main"}}' > "$GITHUB_EVENT_PATH"
allow
for mutation in 'head_branch="other"' 'event="workflow_dispatch"' 'head_sha="wrong"' \
                'head_repository.full_name="other/mnOS"' 'path=".github/workflows/other.yml"' 'conclusion="failure"'; do
    jq ".workflow_run.$mutation" "$GITHUB_EVENT_PATH" > "$tmp/changed.json"
    deny GITHUB_EVENT_PATH="$tmp/changed.json"
done
writers=0
for workflow in .github/workflows/*.yml; do
    grep -Eq '^[[:space:]]+contents: write' "$workflow" || continue
    grep -Fxq '    uses: ./.github/workflows/release-policy.yml' "$workflow"
    grep -Eq '^    needs: .*policy' "$workflow"
    awk '
      /^  [a-zA-Z0-9_-]+:$/ {approved=dependent=0}
      /^    environment: mnos-release$/ {approved=1}
      /^    needs: / {dependent=1}
      /^ +contents: write/ && (!approved || !dependent) {exit 1}
    ' "$workflow"
    writers=$((writers+1))
done
[[ $writers -gt 0 ]]
echo "RELEASE POLICY PASS $count cases, $writers protected publishing workflows"
