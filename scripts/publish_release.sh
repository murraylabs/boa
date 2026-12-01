#!/usr/bin/env bash
# Resume partial uploads without changing bytes already published for a tag.
set -euo pipefail
: "${RELEASE_VERSION:?release tag required}"
: "${GH_REPO:?repository required}"
if [[ ! "$RELEASE_VERSION" =~ ^v[0-9]+\.[0-9]+\.[0-9]+(-[A-Za-z0-9.-]+)?$ ]]; then
    echo 'Invalid release version' >&2
    exit 1
fi
shopt -s nullglob
assets=(dist/*)
if ((${#assets[@]} == 0)); then
    echo 'No release assets found' >&2
    exit 1
fi
if ! gh release view "$RELEASE_VERSION" >/dev/null 2>&1; then
    options=()
    if [[ "$RELEASE_VERSION" == *-* ]]; then options+=(--prerelease); fi
    gh release create "$RELEASE_VERSION" --verify-tag \
        --title "BOA reconstruction $RELEASE_VERSION" \
        --notes-file RELEASE.txt "${options[@]}"
fi
existing=$(gh release view "$RELEASE_VERSION" --json assets --jq '.assets[].name')
temporary=$(mktemp -d)
trap 'rm -rf -- "$temporary"' EXIT
for asset in "${assets[@]}"; do
    name=$(basename "$asset")
    if grep -Fxq -- "$name" <<< "$existing"; then
        gh release download "$RELEASE_VERSION" --pattern "$name" --dir "$temporary"
        if ! cmp -s -- "$asset" "$temporary/$name"; then
            echo "Published asset differs: $name; use a new version tag" >&2
            exit 1
        fi
    else
        gh release upload "$RELEASE_VERSION" "$asset"
    fi
done
