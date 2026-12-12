# Git

Git keeps every version of a project's files.

## Starting

- `git init`: make this folder a repository
- `git clone url`: copy one
- `git status`: what has changed

## Saving a version

1. `git add file` (or `git add .` for everything)
2. `git commit -m "What changed"`

`git log --oneline` lists the versions; `git diff` shows changes not yet added.

## Branches

- `git branch`: list them
- `git switch -c idea`: make one and move to it
- `git switch main`: back
- `git merge idea`: bring idea's changes into this branch

## Sharing

- `git push`: send commits to the remote
- `git pull`: fetch and merge others' work
- `git remote -v`: where the remote is

## Undoing

| Situation | Command |
|---|---|
| Throw away edits to a file | `git restore file` |
| Un-add a file | `git restore --staged file` |
| Fix the last commit's message | `git commit --amend` |
| Undo a commit, keeping a record | `git revert <id>` |
| Put work aside for later | `git stash`, then `git stash pop` |

## Ignoring files

List names or patterns in `.gitignore`: `build/`, `*.log`, `.env`.

## Good habits

- Commit small, related changes with a clear message.
- Pull before you start working.
- Never commit passwords or keys.
