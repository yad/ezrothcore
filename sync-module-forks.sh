#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"

sync_fork() {
    local path="$1"
    local fork_url="$2"
    local upstream_url="$3"
    local branch="$4"
    local repo="$ROOT_DIR/$path"
    local current_branch

    if [[ -n "$(git -C "$repo" status --porcelain)" ]]; then
        printf 'Refusing to sync %s: working tree is not clean.\n' "$path" >&2
        return 1
    fi

    git -C "$repo" remote set-url origin "$fork_url"
    if git -C "$repo" remote get-url upstream >/dev/null 2>&1; then
        git -C "$repo" remote set-url upstream "$upstream_url"
    else
        git -C "$repo" remote add upstream "$upstream_url"
    fi

    git -C "$repo" fetch origin "$branch"
    git -C "$repo" fetch upstream "$branch"

    current_branch="$(git -C "$repo" branch --show-current)"
    if [[ "$current_branch" != "$branch" ]]; then
        if git -C "$repo" show-ref --verify --quiet "refs/heads/$branch"; then
            git -C "$repo" switch "$branch"
        else
            git -C "$repo" switch --track -c "$branch" "origin/$branch"
        fi
    fi

    git -C "$repo" merge --no-edit "origin/$branch"
    git -C "$repo" merge --no-edit "upstream/$branch"
    git -C "$repo" push origin "$branch"
}

sync_fork \
    modules/mod-individual-progression \
    https://github.com/yad/mod-individual-progression.git \
    https://github.com/ZhengPeiRu21/mod-individual-progression.git \
    master

sync_fork \
    modules/mod-forever-paladin \
    https://github.com/yad/wow-mod-forever-paladin.git \
    https://github.com/buildthehomelab/wow-mod-forever-paladin.git \
    main

sync_fork \
    modules/mod-forever-hunter \
    https://github.com/yad/wow-mod-forever-hunter.git \
    https://github.com/buildthehomelab/wow-mod-forever-hunter.git \
    main

sync_fork \
    modules/mod-playerbots-city-life \
    https://github.com/yad/mod-playerbots-city-life.git \
    https://github.com/GScilingo/mod-playerbots-city-life.git \
    main
