#!/bin/sh
# Builds the static Web Serial flasher bundle and publishes it to the remote
# `gh-pages` branch as a single-commit orphan snapshot (keeping binary bloat out
# of `main`).
#
# Usage: scripts/deploy_web.sh [remote]
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
REMOTE="${1:-origin}"

"$ROOT/scripts/build_web.sh"

STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT

cp -R "$ROOT/web/"* "$STAGE/"
: > "$STAGE/.nojekyll"

REPO_URL="$(git -C "$ROOT" remote get-url "$REMOTE")"
COMMIT="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo dev)"

(
  cd "$STAGE"
  git init -q
  git checkout -b gh-pages >/dev/null 2>&1
  git add -A
  git commit -q -m "Deploy XType Web Flasher ($COMMIT)"
  git push --force "$REPO_URL" gh-pages:gh-pages
)

echo "Pushed gh-pages ($COMMIT) to $REMOTE."
if [ -f "$ROOT/web/CNAME" ]; then
  echo "Live URL: https://$(tr -d '[:space:]' < "$ROOT/web/CNAME")/"
elif echo "$REPO_URL" | grep -q 'github\.com'; then
  OWNER_REPO="$(echo "$REPO_URL" | sed -E 's#.*github\.com[:/]([^/]+/[^/.]+)(\.git)?$#\1#')"
  OWNER="$(echo "$OWNER_REPO" | cut -d/ -f1)"
  REPO="$(echo "$OWNER_REPO" | cut -d/ -f2)"
  echo "Live URL: https://${OWNER}.github.io/${REPO}/"
fi
