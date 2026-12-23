#!/usr/bin/env bash
# Publishes a site made by tools/build-site.sh: replaces the gh-pages branch with one commit, so old
# firmware images do not pile up in the repository.
#
#   tools/publish-site.sh SITE_DIR [REMOTE]      (REMOTE: default origin)
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
SITE=$(cd "${1:?usage: tools/publish-site.sh SITE_DIR [REMOTE]}" && pwd)
REMOTE=${2:-origin}
[[ -e "$SITE/.nojekyll" && -e "$SITE/firmware/manifest.json" ]] || { echo "$SITE is not a built site" >&2; exit 1; }
VERSION=$(sed -n 's/.*"version": "\(.*\)".*/\1/p' "$SITE/firmware/manifest.json")
cd "$ROOT"
index=$(mktemp -u)
trap 'rm -f "$index"' EXIT
export GIT_INDEX_FILE=$index
git --work-tree="$SITE" add -A -f .
tree=$(git write-tree)
sign=()
[[ "$(git config --bool commit.gpgsign || true)" == true ]] && sign=(-S)
commit=$(git commit-tree "${sign[@]}" -m "Site for Rockerstep $VERSION" "$tree")
git push --force "$REMOTE" "$commit:refs/heads/gh-pages"
