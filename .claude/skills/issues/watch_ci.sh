#!/usr/bin/env bash
# Waits until every workflow run on PR N's current head commit has finished, then prints the
# check tally and the head. A loop over `gh pr checks` alone exits at once right after a push:
# there are no checks yet, or it still lists the previous head's (on 2026-10-02 one exited
# before any check existed).
#
# A leg cancelled because no runner picked it up ("not acquired by Runner", macOS arm64 capacity,
# #394) never ran: it is re-run here, three times at most, and the tally waits for it. On
# 2026-12-03 two such legs sat unnoticed until the owner said "macos was not run".
#
#   .claude/skills/issues/watch_ci.sh N      # run_in_background; 90 minutes at most
set -u
n=$1
head=$(gh pr view "$n" --json headRefOid -q .headRefOid)
reruns=0
for _ in $(seq 1 90); do
    total=$(gh run list --commit "$head" --json status -q 'length')
    open=$(gh run list --commit "$head" --json status -q '[.[] | select(.status != "completed")] | length')
    # A fork's PR runs only once the owner approves it: its run is "completed" with conclusion
    # action_required and no checks (#394), which the test below would take for a finished run.
    waiting=$(gh run list --commit "$head" --json conclusion -q '[.[] | select(.conclusion == "action_required")] | length')
    if [ "${waiting:-0}" -gt 0 ]; then
        echo "approval needed: a fork's runs wait for the owner to approve them in the Actions tab, head ${head:0:7}"
        exit 2
    fi
    if [ "${total:-0}" -gt 0 ] && [ "${open:-1}" = 0 ]; then
        unrun=()
        for run in $(gh run list --commit "$head" --json databaseId,conclusion -q '.[] | select(.conclusion == "cancelled" or .conclusion == "failure") | .databaseId'); do
            for job in $(gh run view "$run" --json jobs -q '.jobs[] | select(.conclusion == "cancelled") | .databaseId'); do
                if gh api "repos/{owner}/{repo}/check-runs/$job/annotations" -q '.[].message' | grep -q "not acquired by Runner"; then
                    unrun+=("$run")
                    break
                fi
            done
        done
        if [ "${#unrun[@]}" -gt 0 ] && [ "$reruns" -lt 3 ]; then
            reruns=$((reruns + 1))
            for run in "${unrun[@]}"; do gh run rerun "$run" --failed; done
            echo "re-ran legs no runner acquired (run ${unrun[*]}), attempt $reruns"
            sleep 60
            continue
        fi
        gh pr checks "$n" | awk -F'\t' '{print $2}' | sort | uniq -c | awk '{printf "%s=%s ", $2, $1}'
        echo "head ${head:0:7}"
        exit 0
    fi
    sleep 60
done
echo "timeout, head ${head:0:7}"
exit 1
