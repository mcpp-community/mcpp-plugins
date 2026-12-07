# Branch Protection and Review

How a change reaches `main`, who reviews it, and what the repository enforces.
The enforcement is one GitHub ruleset, `main-branch-protect`; its definition is
[`.github/rulesets/main.json`](../.github/rulesets/main.json), a file reviewed
like any other.

## The path of a change

A change is a pull request against `main`. It merges when all of these hold:

- The six CI jobs pass: `consumers (linux x86_64)`, `llvm (linux x86_64, clang +
  libc++)`, `editor (linux x86_64, clangd + libstdc++)`, `rules (macos arm64)`,
  `rules (windows x86_64)` and `deps without Visual Studio (windows x86_64,
  managed msvc)`.
- A code owner of the changed paths has approved it. An author does not approve
  their own pull request.
- Every review conversation is resolved.
- It is squash-merged: one commit per pull request, titled by the pull
  request's title. A release is titled `X.Y.Z: what changed`; any other change
  states what it changes in a declarative sentence.

A push after an approval dismisses the approval. `main` takes no direct push, no
force push and no deletion; its history is linear, and the commit GitHub makes
for a squash merge is signed.

## Who reviews

[`.github/CODEOWNERS`](../.github/CODEOWNERS) routes review. Each area row
(`/rules/`, `/tests/`, `/docs/`, ...) names the package owner. Each plugin row
names the package owner and the plugin's maintainer, for the plugin's module and
its fixtures:

```
/rules/python.cppm              @Sunrisepeak @Shinonome-Ryoko14
/tests/python-*/                @Sunrisepeak @Shinonome-Ryoko14
```

The last matching row wins, so a plugin row follows the area rows and repeats
the package owner. One approval from any owner a row names satisfies that row. A
CODEOWNERS entry counts only for an owner with write access to the repository;
GitHub reports any other as an unknown owner.

## Bypass

[@Sunrisepeak](https://github.com/Sunrisepeak) may merge a pull request without
the approval and the checks above. The bypass applies to pull requests only: a
direct push to `main` stays refused for everyone.

## Changing the ruleset

A change to the rules is a change to `.github/rulesets/main.json`, in a pull
request the package owner approves (`/.github/` is the package owner's). GitHub
does not read the file; an administrator applies it after the merge.

```sh
# create
gh api repos/mcpp-community/mcpp-plugins/rulesets --method POST \
  --input .github/rulesets/main.json

# update: the id is the one `rulesets` lists for main-branch-protect
id=$(gh api repos/mcpp-community/mcpp-plugins/rulesets \
  --jq '.[] | select(.name == "main-branch-protect") | .id')
gh api repos/mcpp-community/mcpp-plugins/rulesets/$id --method PUT \
  --input .github/rulesets/main.json
```

The required checks are job names in
[`ci.yml`](../.github/workflows/ci.yml). A job that is renamed, added or removed
changes the list, and the ruleset is updated in step with the merge that does
it; until then the pull request waits for a name no job reports.
