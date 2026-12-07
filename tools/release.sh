#!/bin/sh
set -eu
fail() { printf '%s\n' "$*" >&2; exit 1; }
tag=${1:-}
printf '%s\n' "$tag" | grep -Eq '^v[0-9]+\.[0-9]+\.[0-9]+$' ||
    fail 'Usage: make release name=v0.1.0'
command -v gh >/dev/null || fail 'Install and authenticate the GitHub CLI first.'
[ -z "$(git status --porcelain)" ] || fail 'Commit all release changes first.'
[ "$(git branch --show-current)" = main ] || fail 'Release from the main branch.'
git fetch origin main
head=$(git rev-parse HEAD)
[ "$head" = "$(git rev-parse origin/main)" ] || fail 'Push main before releasing.'
git verify-commit "$head"
if git rev-parse --verify "refs/tags/$tag" >/dev/null 2>&1; then
    [ "$(git rev-parse "$tag^{commit}")" = "$head" ] || fail "Tag $tag points to a different commit."
    git verify-tag "$tag"
else
    git tag -s "$tag" -m "Super Simple Chat $tag"
fi
git push origin "refs/tags/$tag"
if gh release view "$tag" >/dev/null 2>&1; then
    gh release view "$tag" --json url --jq .url
else
    gh release create "$tag" --verify-tag --title "Super Simple Chat $tag" --generate-notes
fi
