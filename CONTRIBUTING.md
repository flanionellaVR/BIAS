# Contributing to BIAS

This document describes how changes get made to BIAS: how to file an issue, how to open a pull request, and what happens before a change lands on `trackfly`. It stands on its own: everything needed to contribute to this repository is described here. For what BIAS is and how to use it, see [README.md](README.md).

---

## File an issue first

If you hit a problem, notice something odd, or have a question about how something is supposed to work, please open a [GitHub issue](https://github.com/flanionellaVR/BIAS/issues) rather than only mentioning it in chat or fixing it silently.

An issue is where knowledge lives so it can be found again:

- Someone reviewing a pull request later can see *why* a change was made.
- Someone hitting a similar symptom later can search for it and find what was already tried, ruled out, or learned.
- The rest of the team learns about a finding without needing to be told in person.

When you open an issue, collect as much information as you reasonably can: what you were trying to do, what happened instead, the BIAS version, the camera model and backend, the configuration JSON file, whether the FlyTrack plugin was running, relevant log output or screenshots, and anything you already tried. There is no fixed template. More context is more useful than less, even if some of it turns out to be irrelevant.

If you are fixing something and no issue exists yet, take a minute to open one before (or alongside) your pull request. It is fine for the issue to be short. For very small fixes (syntax, one-line fixes) it is acceptable to document the issue and the fix in the pull request instead.

The issue number becomes part of your branch name (see below), so opening the issue first is the natural first step of any change.

## Branching model

We use [GitHub Flow](https://docs.github.com/en/get-started/using-github/github-flow): one long-lived trunk branch that is always in a usable state, plus a short-lived branch for every change, merged back through a reviewed pull request.

### The trunk branch

The trunk of BIAS is `trackfly`. There is no `main` branch in this repository: wherever GitHub or other documentation says `main`, read `trackfly`.

- `trackfly` is **always rig-ready**: every commit on it must build and must be safe to run on a rig. Do not merge half-finished work.
- **Nobody pushes directly to `trackfly`.** All changes arrive via pull requests.
- Rigs run a **build of the tip of `trackfly`**. Do not replace the build on a rig in the middle of an experiment session, and note the version and the commit hash you are running when a session's results matter.
- There are no other long-lived branches: no `development` branch, and no per-person or per-rig branches. Branches that predate this document (`detectfish`, `detectfishAbby`, `vanilla_develop`) are not trunks: what is still useful in them reaches `trackfly` through pull requests.

### Short-lived branches

Every change, whether a feature, a bug fix, or a documentation edit, happens on a branch created from the current tip of `trackfly`.

- **Keep branches small and short-lived.** A branch should represent one topic and should aim to be merged within days, not weeks. If a change is large, split it into a sequence of smaller pull requests.
- **Keep branches current.** If `trackfly` moves while your branch is open, update the branch (merge `trackfly` into it, or rebase if you prefer) before requesting review.
- **Branches are deleted after merging.** The squash commit on `trackfly` is the record.

Branches are named

```
<prefix>/<issue-number>-<short-description>
```

in lowercase, with hyphens between words. If the issue lives in another repository, put that repository's name before the number (`<prefix>/<repository>-<issue-number>-<short-description>`). The prefixes are suggestions and are not enforced. Examples:

```
feature/32-batch-mode
fix/6-unlock-camera-settings-on-connect
test/33-flytrack-smoke-test
chore/34-ci-build-matrix
```

| Prefix | Use for |
|---|---|
| `feature/` | New functionality (a new camera backend, a new plugin option, a new HTTP command) |
| `fix/` | Bug fixes |
| `hotfix/` | A fix for a problem that is breaking a rig right now. Same process as `fix/`, but the prefix signals: review this immediately |
| `docs/` | Documentation only (READMEs, this file, comments) |
| `refactor/` | Restructuring with no intended behavior change |
| `test/` | Adding or improving tests only |
| `chore/` | Maintenance: dependency updates, lockfiles, CI, tooling, formatting |

There is no `release/` prefix. A rig-ready `trackfly` *is* the release; `version.txt` names it.

## Before opening a pull request

There is no automated build or test in CI yet. Before opening a pull request, check what applies to your change:

- **Builds**: BIAS builds on Windows with the tool chain in "Developer Build Instructions" of the README. For a change that does not touch a camera backend, the video-only build (README, "Video-only build") is enough. For a change to a camera backend, build with that backend.
- **Runs with a recorded video**: start `test_gui.exe` with `-i <video file>` and, if your change is near tracking, with the FlyTrack plugin enabled. Confirm that it runs through and that the output looks as before, apart from what you meant to change.
- **HTTP interface**: if you changed a command, its response, or anything about timing, run `tools/stress_test_bias.py` against a running BIAS window and compare dropped frames and latency with a run before your change.
- **With a camera**, on a rig or a bench setup, if the change touches a camera backend, triggering, or acquisition timing. Say which camera.
- **Documentation**: update the README or the files in `doc/` when command line options, HTTP commands, or the configuration JSON change.

Say in the pull request description what you checked (and whether you ran the change on a rig, if it touches rig behavior). A reviewer should not have to guess whether the basics were checked.

Link the pull request to the issue it addresses (`Fixes #123` or `Refs #123`) so the discussion and the change stay connected for anyone reading either one later.

## Review: the four-eye principle, scaled to risk

Every change to `trackfly` needs to be approved by someone other than the person who wrote it, before it is merged. This holds for everyone and for every kind of change, including hotfixes. What is *not* fixed is how much work the review takes. Review effort should match the risk of the change, so that reviews stay quick and do not become a bottleneck.

### Who is responsible for the merged code

The author is responsible for the change: that it does what the issue asks, that it works, and that it does not break anything else. That stays true after it is merged. Approval does not make the reviewer the owner, and the reviewer is not there to find the author's bugs. As the author, do not submit a change and expect the review to catch what you did not check yourself. If you want a second opinion, you can ask before opening a pull request.

The reviewer is a second pair of eyes with three supporting roles:

- **Safeguard.** Someone other than the author looks at the change before it lands, mainly to catch harm to other parts of the system that the author may not have had in view.
- **Staying in the loop.** The reviewer knows what is changing and why. A quick review still serves this purpose.
- **Backup.** If something goes wrong later and the author is not around, the reviewer already knows the change and may be able to step up and help. This does not make them responsible for it.

### The reviewer decides how deep to go

The reviewer can be any collaborator with access to the repository, since there is no fixed list of approvers. The reviewer decides how much scrutiny a change needs, and nobody has to justify choosing a lighter review. If you can review it and you understand what it does, please do.

- **Low risk: trust the author.** Most changes belong here. Trust that the author addressed the issue. Read the diff, point out anything obviously missed, and check that the change does not introduce harm. There is no need to check out the branch or run everything. Typical cases:
  - documentation, typos, and comments
  - tests, tooling, CI, formatting, and dependency updates
  - GUI layout, preview options, and other display-only changes that do not affect tracking or recording
  - added log output or diagnostics that do not change what is recorded or reported
  - build system changes that every developer would notice at once when they fail
  - a fix where a mistake would show up right away as a build error, a crash, an error message, or a visibly wrong preview
- **High risk: review thoroughly.** These are changes that affect everyone who uses this repository and where a mistake could go unnoticed: the experiment runs and data is recorded, but the data is wrong. Understand the change, test it as far as you can, and say so in the review if you could not. Typical cases:
  - a change to what the FlyTrack plugin reports: position, orientation, the choice of head and tail, units, or the image coordinate convention
  - a change to how frame numbers and timestamps are assigned, or to triggering and acquisition timing
  - a change to the HTTP commands or their JSON responses, which other programs poll
  - a change to the configuration JSON format, or to the videos and files BIAS writes
  - a change in a camera backend that could drop or reorder frames without an error
- **In between:** use your judgment, and ask the author when something is unclear.

These examples are aids to judgment, not rules, and the part of the repository a change touches does not decide its category. Two useful questions are: if this change is wrong, who is affected, only the author or everyone? And would we notice? If only the author is affected, or if we would notice, a light review is enough. A reviewer can also change their mind mid-review and go deeper once something looks off.

### Discussion goes into issues, not into the review

If you notice something during a review that could be improved or needs a real discussion, but would not cause harm if the pull request is merged as it is, open a new GitHub issue for it instead of starting a lengthy discussion in the pull request. The author most likely chose the current solution for a reason. If you would prefer a different approach, make your case in the new issue, but do not hold up the review for it.

- **Link the issue from the pull request**, so the author sees it and it is not lost.
- **The author decides what happens next.** The author can pick it up later, or incorporate it into the pull request right away and close the issue. Either is fine.
- **What blocks an approval.** Withhold approval only for things that would cause harm if merged, such as a bug, a broken guide, or a side effect on another part of the system. This is what the "Request changes" option in a GitHub review is for: say what would break, and review again soon after the author has addressed it. Preferences, style, and "I would have done it differently" go into an issue.
- Small comments that are quick to answer ("is this intended?", a typo) can stay in the pull request.

### Keep it moving

The goal is a fast turnaround. If you are busy, or you do not feel able to review a change (for example because you do not know that part of the repository), do not let the pull request sit and do not force yourself through a long review. Say so right away and ask someone else to review it, or tell the author so they can request another reviewer.

### As the author

You own the change (see above). Make the reviewer's job easier: explain in the pull request what you changed and why, what you tested, and anything a reviewer should pay particular attention to (for example "I could not test this with a Spinnaker camera"). It also helps to say what kind of change it is (for example "docs only"), but this is a hint. The reviewer decides how much review the change gets. If nobody picks the review up within a reasonable time, ask a specific person directly.

A `hotfix/` pull request follows the same risk-based rule. The prefix only signals urgency, so contact a reviewer directly rather than waiting for them to notice it.

## Merging

- **Squash merge only.** Each branch becomes exactly one commit on `trackfly`, so trunk history stays linear and readable, and work-in-progress commits on the branch do not matter. Use the "Squash and merge" option of the merge button on GitHub.
- The squash commit message follows the branch prefix, in the [Conventional Commits](https://www.conventionalcommits.org/) style:

  ```
  fix: end an acquisition that was never ended when connecting a Spinnaker camera (#6)
  ```

  GitHub pre-fills this from the pull request title, so write pull request titles in this form.
- The author merges after approval (and after any required checks pass).
- Merged branches are deleted.

## Repository settings (branch protection)

To make the rules above mechanical rather than a matter of discipline, the trunk should be configured with a GitHub ruleset or branch protection:

- Require a pull request before merging, with **1 required approval** (the depth of the review behind that approval is up to the reviewer, see above).
- Dismiss stale approvals when new commits are pushed.
- Block direct pushes and force pushes to `trackfly`; include administrators.
- Allow only **squash merging**.
- Enable "automatically delete head branches".

Where GitHub does not offer branch protection for this repository (private repositories on some plans), the first three points hold by convention.

## Summary

1. See something, or want to change something? Open an issue with as much context as you can gather.
2. Branch off `trackfly`, named `<prefix>/<issue-number>-<short-description>`.
3. Make your change, build BIAS, and run it with a recorded video (and with a camera, if you touched acquisition).
4. Open a pull request against `trackfly`, link the issue, describe what you tested.
5. Get approval from at least one other person. The reviewer decides how deep to look: a quick check for low-risk changes (most of them: a mistake would be noticed), a thorough review and testing for high-risk ones (a mistake could silently end up in recorded data). Anything that needs discussion goes into a new issue linked from the pull request, not into a long review thread.
6. Squash-merge; the branch is deleted.

## Where the review approach comes from

Scaling review effort to risk, trusting the author, and keeping review from becoming a bottleneck is not new. These sources describe similar rules:

- **Google, [The Standard of Code Review](https://google.github.io/eng-practices/review/reviewer/standard.html)**: approve a change once it clearly improves the code, even if it is not perfect, and do not block on personal preference. See also [how fast to review](https://google.github.io/eng-practices/review/reviewer/speed.html).
- **Winters, Manshreck, Wright: *Software Engineering at Google* (O'Reilly, 2020), [chapter 9 "Code Review"](https://abseil.io/resources/swe-book/html/ch09.html)**: review serves several purposes besides finding bugs, such as sharing knowledge and keeping others informed.
- **Forsgren, Humble, Kim: *Accelerate* (IT Revolution, 2018)**: heavyweight change approval did not improve stability and slowed delivery; lightweight peer review did better. The data is observational, so read it as supporting evidence, not proof.
- **Pieter Hintjens, [C4, the Collective Code Construction Contract](https://rfc.zeromq.org/spec/42/)**: merge acceptable patches quickly and handle disagreement afterwards in new issues. The rule on discussion going into issues follows the same idea.

## Changelog

- 2026-12-01: first version of this document (GitHub Flow, issue first, four-eye review scaled to risk).
