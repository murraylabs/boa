#!/usr/bin/env bash
# Bind the version to the tested main commit without moving an existing tag.
set -euo pipefail
: "${RELEASE_VERSION:?release version required}"
: "${RELEASE_COMMIT:?tested commit required}"
: "${GH_REPO:?repository required}"
if [[ ! "$RELEASE_VERSION" =~ ^v[0-9]+\.[0-9]+\.[0-9]+(-[A-Za-z0-9.-]+)?$ ]]; then
    echo 'Invalid release version' >&2
    exit 1
fi
# Fetch main again so ancestry is checked against the current remote branch.
git fetch origin main
git merge-base --is-ancestor "$RELEASE_COMMIT" FETCH_HEAD
if git ls-remote --exit-code origin "refs/tags/$RELEASE_VERSION" >/dev/null; then
    git fetch origin "refs/tags/$RELEASE_VERSION"
    actual=$(git rev-parse 'FETCH_HEAD^{commit}')
    if [[ "$actual" != "$RELEASE_COMMIT" ]]; then
        echo 'Existing tag does not match the tested commit; use a new version' >&2
        exit 1
    fi
else
    status=$?
    # ls-remote returns 2 only when no matching ref exists. Fail on network errors.
    if [[ "$status" != 2 ]]; then exit "$status"; fi
    gh api --method POST "repos/$GH_REPO/git/refs" \
        -f "ref=refs/tags/$RELEASE_VERSION" -f "sha=$RELEASE_COMMIT" >/dev/null
fi
