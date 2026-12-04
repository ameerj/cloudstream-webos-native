#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Checks out Native App Kit at the commit this project builds on (docs/kit-patches/README.md) into
# external/webos-native-app-kit, with this project's kit patches (docs/kit-patches/*.patch, in name
# order) applied on top by `git am`. A fresh clone is made at that commit and patched. An existing
# checkout is left alone when it is already the pinned commit plus exactly these patches (compared by
# patch id, so commits of them made by hand count too); at the pinned commit alone it gets them applied;
# anywhere else it is moved to the pinned commit and patched, but only if it has no local changes.
# The patches are committed with a fixed identity and their own dates, so every checkout gets the same
# commit ids.
#   tools/fetch-kit.sh            fetch or verify
#   tools/fetch-kit.sh --print    print the pinned commit
set -euo pipefail

KIT_REPO=https://github.com/Native-Webos/webos-native-app-kit.git
KIT_COMMIT=c8eec8b5bd61b61cb7c8369743bf9b2097694afc

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DIR="$ROOT/external/webos-native-app-kit"

if [[ "${1:-}" == --print ]]; then
    echo "$KIT_COMMIT"
    exit 0
fi

shopt -s nullglob
PATCHES=("$ROOT"/docs/kit-patches/*.patch)
shopt -u nullglob
N=${#PATCHES[@]}

kit() { git -C "$DIR" "$@"; }

# The stable patch ids of the patch files, and of the commits from the pinned one to HEAD.
patch_ids() {
    local p
    for p in "${PATCHES[@]}"; do tr -d '\r' < "$p" | kit patch-id --stable | cut -d' ' -f1; done
}
head_ids() {
    local c
    for c in $(kit rev-list --reverse "$KIT_COMMIT..HEAD"); do kit show "$c" | kit patch-id --stable | cut -d' ' -f1; done
}

apply_patches() {
    [[ $N -eq 0 ]] && return 0
    export GIT_COMMITTER_NAME="csweb fetch-kit" GIT_COMMITTER_EMAIL="fetch-kit@csweb.invalid"
    if ! kit -c commit.gpgsign=false am -q --committer-date-is-author-date "${PATCHES[@]}"; then
        kit am --abort || true
        echo "fetch-kit: the patches in docs/kit-patches do not apply on $KIT_COMMIT" >&2
        exit 1
    fi
}

done_msg() {
    if [[ $N -eq 0 ]]; then
        echo "fetch-kit: $DIR at $KIT_COMMIT"
    else
        echo "fetch-kit: $DIR at $KIT_COMMIT + $N patches ($(kit rev-parse --short HEAD))"
    fi
}

if [[ ! -d "$DIR/.git" ]]; then
    mkdir -p "$DIR"
    kit init -q
    kit remote add origin "$KIT_REPO"
fi
if [[ -d "$DIR/.git/rebase-apply" ]]; then
    echo "fetch-kit: $DIR has a git am or rebase in progress; finish or abort it first" >&2
    exit 1
fi
HEAD_COMMIT="$(kit rev-parse -q --verify HEAD 2>/dev/null || true)"
if [[ -n "$HEAD_COMMIT" ]]; then
    # Already the pinned commit plus exactly these patches.
    if [[ "$(kit rev-parse -q --verify "HEAD~$N" 2>/dev/null || true)" == "$KIT_COMMIT" ]] &&
        [[ "$(head_ids)" == "$(patch_ids)" ]]; then
        done_msg
        exit 0
    fi
fi
if [[ -n "$(kit status --porcelain --untracked-files=no 2>/dev/null)" ]]; then
    echo "fetch-kit: $DIR has local changes; not moving it to $KIT_COMMIT" >&2
    exit 1
fi
if [[ "$HEAD_COMMIT" != "$KIT_COMMIT" ]]; then
    kit fetch -q --depth 1 origin "$KIT_COMMIT"
    kit -c advice.detachedHead=false checkout -q "$KIT_COMMIT"
fi
apply_patches
done_msg