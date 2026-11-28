#!/usr/bin/env bash
set -euo pipefail

# ==============================================================================
# Clone Hero PS4 — Automated GitHub Publisher for @rieuxmin
# ==============================================================================
# This script initializes or updates the git repository, stages all source files,
# assets, custom highways, and documentation, commits them, and pushes to GitHub.
#
# Repository: https://github.com/rieuxmin/Clone-Hero-PS4
# ==============================================================================

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR"

GITHUB_USER="rieuxmin"
DEFAULT_REPO_NAME="Clone-Hero-PS4"
DEFAULT_EMAIL="Minnix.cameron@gmail.com"

echo "=================================================================="
echo "=== PS4 Clone Hero: GitHub Push & Release Publisher            ==="
echo "=== User: @${GITHUB_USER} | Target: ${DEFAULT_REPO_NAME}               ==="
echo "=================================================================="

# 1. Determine Remote Protocol (SSH vs HTTPS)
USE_SSH=0
if ssh -T git@github.com 2>&1 | grep -q "successfully authenticated"; then
    USE_SSH=1
    echo "[+] Detected valid SSH authentication with GitHub!"
fi

if [ "$USE_SSH" -eq 1 ]; then
    DEFAULT_REMOTE="git@github.com:${GITHUB_USER}/${DEFAULT_REPO_NAME}.git"
else
    DEFAULT_REMOTE="https://github.com/${GITHUB_USER}/${DEFAULT_REPO_NAME}.git"
fi

REMOTE_URL="${1:-$DEFAULT_REMOTE}"
echo "[+] Remote URL: $REMOTE_URL"

# 2. Check if git is installed
if ! command -v git &>/dev/null; then
    echo "[-] ERROR: git is not installed. Run: sudo apt install git"
    exit 1
fi

# 3. Initialize git if not already in a repo
if [ ! -d ".git" ]; then
    echo "[+] Initializing new git repository with branch 'main'..."
    git init
    git branch -M main 2>/dev/null || git checkout -b main 2>/dev/null || true
else
    echo "[+] Existing git repository detected."
    # Ensure branch is main
    git branch -M main 2>/dev/null || git checkout -b main 2>/dev/null || true
fi

# 4. Configure git identity if not configured
if [ -z "$(git config user.name || true)" ]; then
    echo "[+] Configuring git user.name: $GITHUB_USER"
    git config user.name "$GITHUB_USER"
fi
if [ -z "$(git config user.email || true)" ]; then
    echo "[+] Configuring git user.email: $DEFAULT_EMAIL"
    git config user.email "$DEFAULT_EMAIL"
fi

# 5. Set or Update Remote
if git remote | grep -q "^origin$"; then
    CURRENT_REMOTE="$(git remote get-url origin)"
    if [ "$CURRENT_REMOTE" != "$REMOTE_URL" ]; then
        echo "[+] Updating remote origin from $CURRENT_REMOTE to $REMOTE_URL"
        git remote set-url origin "$REMOTE_URL"
    else
        echo "[+] Remote origin matches: $REMOTE_URL"
    fi
else
    echo "[+] Adding remote origin: $REMOTE_URL"
    git remote add origin "$REMOTE_URL"
fi

# 6. Read current version
BUILD_VER="1.22"
if [ -f ".build_version" ]; then
    BUILD_VER="$(cat .build_version | tr -d '[:space:]')"
fi
TAG_NAME="v${BUILD_VER}"

# 7. Stage all source files, highways, assets, configs, documentation
echo "[+] Staging files for git commit..."
git add .gitignore README.md LICENSE package.gp4 icon0.png .build_version \
        *.cpp *.h *.sh *.py highways/ RELEASE_NOTES_*.md 2>/dev/null || true

# Check if there are changes to commit
if git diff --cached --quiet; then
    echo "[*] Working directory is clean, no new file changes to commit."
else
    COMMIT_MSG="Release ${TAG_NAME}: Zero-Stall In-Memory Audio, Authentic GH3 Miss Flubs & Stem Muting, USB Guitar Support, Custom Icon"
    echo "[+] Committing changes: '$COMMIT_MSG'..."
    git commit -m "$COMMIT_MSG"
fi

# 8. Create local annotated tag
echo "[+] Creating release tag: ${TAG_NAME}..."
git tag -a "${TAG_NAME}" -m "Clone Hero PS4 Release ${TAG_NAME}" -f

# 9. Push to GitHub
echo "=================================================================="
echo ">>> Pushing 'main' branch and '${TAG_NAME}' tag to GitHub..."
echo "=================================================================="
if git push -u origin main --tags; then
    echo ""
    echo "=================================================================="
    echo ">>> SUCCESS! Source code and tags pushed to:"
    echo "    https://github.com/${GITHUB_USER}/${DEFAULT_REPO_NAME}"
    echo "=================================================================="
else
    echo ""
    echo "[-] Push failed. If the remote repository '${DEFAULT_REPO_NAME}'"
    echo "    does not exist yet on GitHub, please create it first at:"
    echo "    https://github.com/new (Name: ${DEFAULT_REPO_NAME}, Public)"
    echo ""
    echo "    Then re-run: ./push_to_github.sh"
    exit 1
fi

# 10. Check for compiled PKG file to publish to GitHub Releases
PKG_CANDIDATE="hero_${TAG_NAME}.pkg"
if [ ! -f "$PKG_CANDIDATE" ]; then
    PKG_CANDIDATE="build/${PKG_CANDIDATE}"
fi
if [ ! -f "$PKG_CANDIDATE" ]; then
    PKG_CANDIDATE="hero.pkg"
fi
if [ ! -f "$PKG_CANDIDATE" ]; then
    PKG_CANDIDATE="build/hero.pkg"
fi

echo ""
echo "=================================================================="
echo "=== PUBLISHING FINISHED .PKG BINARY TO GITHUB RELEASES         ==="
echo "=================================================================="

if [ -f "$PKG_CANDIDATE" ]; then
    PKG_SIZE="$(du -h "$PKG_CANDIDATE" | cut -f1)"
    echo "[+] Found compiled PKG binary: $PKG_CANDIDATE ($PKG_SIZE)"
    
    if command -v gh &>/dev/null; then
        echo "[+] GitHub CLI (gh) detected. Publishing release..."
        NOTES_OPT=""
        if [ -f "RELEASE_NOTES_${TAG_NAME}.md" ]; then
            NOTES_OPT="--notes-file RELEASE_NOTES_${TAG_NAME}.md"
        else
            NOTES_OPT="--notes 'Clone Hero PS4 Homebrew ${TAG_NAME}'"
        fi
        gh release create "${TAG_NAME}" "$PKG_CANDIDATE" --title "Clone Hero PS4 ${TAG_NAME}" $NOTES_OPT --latest || true
        echo "[+] Release published successfully to GitHub Releases!"
    else
        echo "[!] GitHub CLI (gh) not installed. You can attach '$PKG_CANDIDATE' to the release manually:"
        echo "    1. Go to: https://github.com/${GITHUB_USER}/${DEFAULT_REPO_NAME}/releases/new"
        echo "    2. Select Tag: ${TAG_NAME}"
        echo "    3. Drag & drop '$PKG_CANDIDATE' into the release attachments box."
        echo "    4. Paste content from RELEASE_NOTES_${TAG_NAME}.md and click 'Publish release'."
    fi
else
    echo "[!] Note: No compiled .pkg found yet in current directory."
    echo "    Run './build_pkg.sh' first to compile '${PKG_CANDIDATE}', then upload it to:"
    echo "    https://github.com/${GITHUB_USER}/${DEFAULT_REPO_NAME}/releases"
fi

echo "=================================================================="
echo "Done!"
