# 0001: Repository and build environment

| | |
|---|---|
| Status | **Accepted**: phases 1–4 implemented, review fixes applied; S3 (Podman on Windows) and the cross-machine Windows S2 check open |
| Author | Rob G |
| Created | 2026-10-29 |
| Revised | 2026-11-30, `lint` reports the findings in a diff's changed files without a build, runs clang-tidy on `src/` only, and `lint --all` is the release check (§8, §12). 2026-11-25, agent docs' size rule is a byte and line-length budget that `doctor --docs` checks (§10.1). 2026-11-17, unity builds removed (rule 26); GCC without `-Weffc++` (rule 15). 2026-11-16, one precompiled header per header and build folder (rule 19). 2026-11-14, CI runs one build per job: `releasedbg` leaves `container (linux-clang)`, and `windows` and `macos` split into a release and an ASan entry, nine required checks in all (§11.2, §12). 2026-11-09, large binary assets in Git LFS through Pixi, set up by `setup` ([0001.1](0001.1-git-lfs.md); D14 in §2, §4, §5.1, §6.1, §8, §12). 2026-11-08, `atlas` also writes the manifest `assets/manifest.yaml` from `art/scenes.toml` (§4, §8). 2026-11-06, CI's `container (linux-clang)` builds `releasedbg` (§12). 2026-11-05, `profile` records with `tracy-capture` (rule 22, §8); review rounds capped at 3 (§10); `atlas`, `assets/`, `art/` and generated headers in `src/<module>/generated/` recorded (§4, §8); `check` builds `releasedbg` once (§8); rule 15's `-Wpadded` exclusion kept (the user's call). 2026-11-01, rule 15 also excludes Clang's `-Wpadded`; rule 25: each module's Doxygen group in `src/<module>/module.dox`; rule 27: headers under `src/<module>/internal/` may include their module's libraries, and `lint` checks the module direction (`MODULES`; 0002 §4). Earlier the same day, editor configuration: the committed `.vscode/settings.json` points VS Code's clangd at the pinned clangd (§4 notes, Q6). Earlier the same day, O2 answered by the architecture doc (0002 §12.1; proposed while 0002 is a draft), which also carries O5 and O6 (its §15). 2026-10-31, `main` only through pull requests with green CI, by ruleset (§11.2, §12). Earlier the same day, releases: a `vX.Y.Z` tag makes CI draft the GitHub release with every preset's archives, the macOS app included, unsigned until O6 (§12). Earlier the same day, logging: Quill and Tracy each behind one facade header, six log levels to the console and a rotating file in the per-user data folder (§7.1 rule 28); standard headers only through the precompiled headers (rule 19); sized number types (rule 29); `lint` ignores only listed false positives in library code (rule 16). Earlier the same day, development tooling: Tracy profiling in `releasedbg`, coverage, libFuzzer, Doxygen with enforced header docs, unity builds configured but off, and no dependency in a header (§7.1 rules 22–27); `fmt` and `lint` cover the diff, and a pre-commit hook checks formatting (§8); agent briefs as a kind of agent knowledge (D10, §10.1); every branch reviewed by a fresh subagent before merge. Earlier, 2026-10-30, review: LTO, PCH, split debug info and hardening (§7.1 rules 18–21); clean-room `artifact` with release zips; `selftest`, ruff and actionlint in the gate; Linux CI jobs on `main`; AGPL-3.0-or-later with third-party notices; large assets deferred (O5). Earlier, phase 4: GitHub Actions CI on Linux, Windows and macOS runners (§12); `macos-clang` implemented (§5.7, S7 passed); S5 passed in CI. Earlier the same day: macOS planned as a native `macos-clang` preset (D13). 2026-10-29: development runs natively in a portable Pixi environment; containers only produce artefacts; headers only (no C++ modules); Conventional Commits + git-cliff + SemVer; open questions Q1–Q10 resolved (Appendix B); knowledge split across AGENTS.md, skills and design docs (§10); Steam Runtime dropped, so Linux artefacts are built in an Ubuntu + Pixi image with the glibc baseline set by the conda-forge sysroot |
| Scope | Repository layout, development environment, artefact containers, toolchain pinning, testing, build tooling, commits and versioning, agent knowledge (AGENTS.md and skills) |

---

## 1. Goals and non-goals

### Goals

1. **Portable, replicable development environment.** The repository declares its whole native toolchain: compilers, XMake, debuggers, formatters and Python. A single command installs it into a project-local environment, the same way a virtual environment works, on Linux and Windows. You develop by opening the folder in an editor on the host. There are no containers in the development loop.
2. **Reproducible build artefacts.** Containers have one job: producing release artefacts that are identical for the same commit, whichever machine builds them.
3. **The same compilers everywhere.** The development environment and the artefact containers install from **one lock file**.
4. **Portable Linux binaries.** Linux artefacts run on any distro with glibc at or above a pinned baseline. The conda-forge sysroot sets that baseline, and the C++ runtime is linked statically.
5. **Three compilers:** GCC, Clang (with libc++) and MSVC, all building C++23 through XMake. The project uses conventional headers, not C++ modules.
6. **One command surface** for humans, CI and agents.
7. **Open-source tooling first:** Pixi/conda-forge, Podman, XMake, LLVM, GCC, Wine, Python and git-cliff. Proprietary pieces (MSVC, the Windows SDK) are isolated and pinned.
8. **Test-suite ready.** doctest unit tests run on every preset, and the layout scales to a large suite.
9. **Machine-readable history.** Conventional Commits from the first commit, so changelogs and SemVer versions are generated, not written by hand.
10. **Agent-maintainable.** Agents get short, always-loaded facts from AGENTS.md and load procedures as skills on demand. Both are kept current as part of normal work.

### Non-goals (for this document)

- Engine and game architecture, and the choice of graphics, audio and windowing libraries. This includes which Linux libraries are bundled and which are expected from the system (O2).
- Store integration, packaging and depots.
- Console platforms.

---

## 2. Decisions at a glance

| # | Decision | Rationale |
|---|---|---|
| D1 | **Pixi** ([pixi.sh](https://pixi.sh)) defines the development environment in `pixi.toml` with a committed `pixi.lock`. The environment lives in `.pixi/` inside the project. | It works like a venv, but for native tools. conda-forge ships GCC, Clang, lld, libc++, clang-format, clang-tidy, clangd, gdb, lldb, XMake, Python and git-cliff. One lock file covers Linux and Windows. conda-forge usually trails upstream compiler releases by weeks to months, which is accepted. |
| D2 | **Podman (rootless)** is the container engine, used **only for artefact builds** and container-based checks. Containerfiles follow the OCI format. | Open source and daemonless. Runs on Windows through `podman machine` (WSL2). |
| D3 | **Linux artefacts are built in `project_n-linux`**: Ubuntu LTS pinned by digest, plus `pixi install --locked`. The image has no distro compilers. The glibc baseline comes from the conda-forge sysroot pinned in `pixi.toml`. The C++ runtime is linked statically (`-static-libstdc++` for GCC, static libc++ for Clang). | Artefacts use exactly the development compilers. The container's job is isolation, not providing tools. Ubuntu is the most common base image. |
| D4 | **All images use Ubuntu LTS**, pinned by digest, with apt pinned to a snapshot date for the few distro packages (Wine). | One base to pin and update. |
| D5 | **MSVC artefacts are built under Wine** ([msvc-wine](https://github.com/mstorsjo/msvc-wine)) in an image layered on `project_n-linux`. MSVC itself is installed outside the image and mounted in. | Podman can't run Windows containers, and conda-forge can't ship MSVC. The MSVC licence forbids redistribution, so no image contains it and images can be cached in a registry. |
| D6 | **On native Windows, MSVC comes from pinned Build Tools**: a versioned `.vsconfig` component, selected through XMake's `--vs_toolset`. Everything else comes from the Pixi environment. | MSVC is the one tool Pixi can't provide, so it is pinned separately. |
| D7 | **XMake** owns the build graph, dependencies (`xmake-repo` packages with a committed lock file) and tests (`add_tests`, `xmake test`). | Avoids duplicating XMake features in scripts. |
| D8 | **`tools/project_n.py` is the one entry point.** It is stdlib-only Python, exposed as the Pixi task `project_n`, so you run `pixi run project_n <command>`. | It hides Podman, the per-preset XMake config and the release steps. `pixi run` guarantees the pinned tools are on PATH. |
| D9 | **Native is the default for every command except `artifact`.** `windows-msvc` falls back to its container on Linux hosts. | Development and testing happen in the Pixi environment, and containers are used only when needed. |
| D10 | **Knowledge has three tiers, plus subagent briefs.** AGENTS.md holds short facts and pointers and is always loaded. Skills hold procedures and detail and are loaded on demand. Design docs hold rationale. Agent briefs (`.claude/agents/`) give a subagent its role and report format and point to skills for procedure. Each fact lives in exactly one place (§10). | Keeps agent context small and procedures complete, with no duplicated text that can drift. |
| D11 | **Conventional Commits 1.0.0**, checked by `project_n commit-check` through a committed `commit-msg` hook. **Linear history**: rebase only, no merge commits. | Rules and enforcement from day one, with no extra dependency. |
| D12 | **git-cliff** generates `CHANGELOG.md` and the next **SemVer** version from commits. `project_n release` applies both atomically. | One command per release, and the version is always derived from history. |
| D13 | **macOS is a native-only preset, `macos-clang`** (Apple Silicon), built in the Pixi environment on a Mac or a CI macOS runner. No cross-compiling, VM or compatibility layer on Linux. | osxcross needs the Xcode SDK and a macOS VM needs macOS itself; both licences allow use only on Apple hardware. Neither could run the game either: no Metal outside real Macs. |
| D14 | **Large binary assets are in Git LFS** (fonts, and the PNGs in `assets/` and `tests/reference/`), with `git-lfs` a Pixi package that git runs through filters `project_n setup` writes into the clone's local config ([0001.1](0001.1-git-lfs.md)). | Answers O5: history stays small as painted art grows, and no host `git-lfs` is needed, nor trusted. |

---

## 3. Build matrix

A **preset** is the combination of target platform and toolchain. The build mode (`debug`, `release`, `releasedbg`) is an orthogonal flag.

| Preset | Target | Compiler source | Development (native) | Artefact / container check | Tests run in |
|---|---|---|---|---|---|
| `linux-gcc` | Linux x86_64 | conda-forge GCC (`pixi.lock`) | Pixi env on host | `project_n-linux` | Pixi env; Linux image |
| `linux-clang` | Linux x86_64 | conda-forge Clang + libc++ (`pixi.lock`) | Pixi env on host | `project_n-linux` | Pixi env; Linux image |
| `windows-msvc` | Windows x64 | MSVC 14.50.35717 (VS 2026, msvc-wine `--msvc-version 18.0`) + Windows SDK 10.0.26100: `.vsconfig` natively, msvc-wine in the container | Windows host: Pixi env + Build Tools | `project_n-msvc` | Wine in container; native Windows is authoritative |
| `macos-clang` (§5.7) | macOS arm64 | conda-forge Clang + libc++ (`pixi.lock`), Apple SDK from the Xcode Command Line Tools | Mac: Pixi env | none: `artifact` runs natively on a Mac or CI runner | Pixi env on macOS |

Possible later additions, not part of the initial setup:

- `windows-clang-cl`. Clang is in the Pixi environment on Windows, so this preset costs little.

**Pins confirmed by S4** (Linux, 2026-10-29). Phase 2 commits them to `pixi.toml`. Every direct dependency is pinned with `==` (§6.1). The Clang activation package is versioned by major.minor only (`==22.1`).

| Package | Version | Notes |
|---|---|---|
| `gxx_linux-64` (GCC) | 16.2 | Linux only |
| `clangxx_linux-64` (`clangxx_osx-arm64` on macOS), `lld`, `libcxx`, `libcxx-devel`, `clang-format`, `clang-tools`, `lldb` | 22.1.8 | One version for all LLVM packages (§7.1 rule 9). Moves to 23 once conda-forge ships lldb 23. `libcxx` is used on Linux only |
| `sysroot_linux-64` | 2.28 | glibc baseline. S4 binaries needed at most glibc 2.27 |
| `xmake` | 3.1.2 | |
| `gdb` | 18.1 | Linux only |
| `git-cliff` | 2.14.2 | |
| `gh` | 2.102.0 | GitHub CLI for `publish` |
| `ruff` / `actionlint` | 0.17.3 / 1.7.12 | `lint` checks project_n.py and the CI workflow |
| `python` (+ `pip`, `setuptools`, `wheel`) | 3.14.x | XMake only accepts a build-tool Python that has all three |
| `wayland` | 1.26 | Provides only the build-machine `wayland-scanner` (§7.1) |
| `doxygen` / `gcovr` | 1.18.0 / 8.8 | `docs` and `lint`'s header doc check (rule 25) / `coverage` (Linux only) |
| `tracy-profiler-gui` | 0.14.1 | The Tracy viewer, in its own `profiler` environment (rule 22). Equal to the `tracy` client from xmake-repo |
| `tracy-profiler-capture` | 0.14.1 | Tracy's command-line recorder, `tracy-capture`, for `profile` (rule 22). Equal to the viewer |
| `directx-shader-compiler` / `spirv-cross` / `spirv-tools` | 1.10.2605.37 / 1.4.363.0 / 2026.4 | `shaders`: HLSL to SPIR-V and DXIL, SPIR-V to MSL, `spirv-val` on the SPIR-V (0002 §8.8). Linux and Windows only: conda-forge has no osx-arm64 build, and macOS uses the committed binaries |
| `patchelf` | 0.19.2 | Used by `artifact` to strip the rpath that conda's GCC hard-codes |
| `doctest` / `libsdl3` | 2.5.3 / 3.4.16 | Come from `xmake-repo`, not Pixi. Listed for reference |

MSVC 14.50.35717 and Windows SDK 10.0.26100 were confirmed in S1 (container). S5 confirms the native Windows `.vsconfig` components match.

---

## 4. Repository layout

```
project_n/
├── AGENTS.md                 # always-loaded agent guide (§10.3)
├── README.md                 # human quick start: install, set up, build, release, licence
├── LICENSE                   # AGPL-3.0 text (the project is AGPL-3.0-or-later)
├── THIRD_PARTY_NOTICES.md    # licences of the libraries release builds include; copied into dist/
├── CHANGELOG.md              # generated by git-cliff at release time; never hand-edited
├── dev  dev.cmd              # shorthand for `pixi run project_n` (POSIX sh / cmd)
├── pixi.toml / pixi.lock     # dev environment; lock committed (linux-64, win-64, osx-arm64)
├── xmake.lua                 # C++23, warnings, toolchains, LTO, hardening, set_version()
├── xmake-requires.lock       # committed package lock
├── xmake/repo/               # local xmake package overrides (§7.1 rule 7)
├── .clang-format  .clang-tidy  .clangd  .editorconfig  .gitattributes  .gitignore
├── .vscode/                  # settings.json: the clangd extension uses the pinned clangd; extensions.json
├── .githooks/               # POSIX sh: commit-msg (`commit-check`), pre-commit (`fmt --staged`), pre-push (Git LFS uploads)
├── .github/                  # CI (§12): workflows/ci.yml, actions/lfs/ (Git LFS, cached), dependabot.yml, actionlint.yaml, AGENTS.md
├── .claude/CLAUDE.md         # "@../AGENTS.md": Claude Code reads it here, keeping the root shorter
├── .claude/agents/           # subagents with a fresh context: branch-reviewer (pre-merge review), log-triage, bug-reproducer
├── .claude/skills/           # on-demand procedures (§10.4): git-commit, agent-docs, release,
│                             # bump-toolchain, add-dependency, fix-xmake-package, fix-bug, review-branch,
│                             # handover, look-at-the-game
├── tools/
│   ├── AGENTS.md
│   ├── project_n.py          # the single entry point (§8)
│   ├── test_project_n.py     # unittest self-checks (`project_n selftest`)
│   ├── cliff.toml            # git-cliff: changelog template + SemVer bump rules (`release`)
│   ├── debug/gdbinit         # pretty-printer registration (§7.1 rule 8)
│   └── env/activate.sh       # Pixi activation on linux-64: gdbinit hook (§7.1 rule 8)
├── containers/
│   ├── AGENTS.md
│   ├── .containerignore      # build context filter (`podman build --ignorefile`)
│   ├── linux.Containerfile   # Ubuntu LTS (digest) + pixi + `pixi install --locked`
│   ├── msvc.Containerfile    # FROM project_n-linux + Wine + msvc-wine; MSVC mounted at /opt/msvc
│   └── windows/buildtools.vsconfig
├── src/                      # structure decided by the architecture doc; pch.hpp; <module>/generated/: headers `shaders` and `atlas` write
│   └── AGENTS.md
├── assets/                   # what the game loads at runtime, shipped beside it: sprites/ (PNGs, PROVENANCE.md), fonts/ (fonts, OFL.txt, PROVENANCE.md); large files in Git LFS
├── art/                      # sprites.toml (sprite list, foot points), scenes.toml (each scene's sprites), placeholders.py (procedural art), atlas.sha256
├── shaders/                  # HLSL, <name>.<stage>.hlsl; bin/: the committed binaries `shaders` writes (0002 §8.8)
├── tests/                    # xmake.lua, unit/<area>/, unit/pch.hpp, fuzz/<target>.cpp + fuzz/corpus/, bench/, reference/ (pictures, 0002 §8.9)
│   └── AGENTS.md
└── docs/                     # design/: numbered design docs (rationale tier); Doxyfile (`docs`)
```

Other notes:

- Editor configuration is committed only where it pins a tool: `.vscode/settings.json` points VS Code's clangd extension at the Pixi environment's clangd, whose built-in formatting and clang-tidy then match the pinned clang-format and clang-tidy (2026-11-01: the host's newer clangd reported warnings the pinned builds never see). Its path is Linux's and macOS's; on Windows the env keeps clangd at `.pixi/envs/default/Library/bin/clangd.exe`, so a Windows host edits that line and keeps the edit local with `git update-index --skip-worktree .vscode/settings.json`.
- Nested AGENTS.md files exist only where an area has rules that differ from its parent's.
- Skills beyond the initial two were added as described in §10.5.

---

## 5. Environments

### 5.0 Installing host prerequisites

Every build tool comes from Pixi, so the host needs only the tools below. Install each one **when the phase that needs it starts**, not all up front.

- **README.md carries this table for humans** (since phase 2), and `doctor` (`INSTALL_HINTS` in `tools/project_n.py`) checks each tool and prints the install command for the current OS. Keep the three in sync.
- Agents never install system packages themselves. They run `doctor` and give the user its instructions.

| Tool | Needed from | Linux (CachyOS / Arch) | Windows | Dev machine (2026-10-29) |
|---|---|---|---|---|
| Git | phase 0 | `sudo pacman -S git` | `winget install Git.Git` | 2.56 ✓ |
| **Pixi** | phase 1 (S4) | `sudo pacman -S pixi` (in `extra`). Elsewhere: `curl -fsSL https://pixi.sh/install.sh \| sh`, then add `~/.pixi/bin` to PATH (fish: `fish_add_path ~/.pixi/bin`) | `winget install prefix-dev.pixi` | ✓ |
| Podman | phase 1 (S1, S6) | `sudo pacman -S podman`. Rootless mode needs subordinate IDs; if `podman info` reports an error, run `sudo usermod --add-subuids 100000-165535 --add-subgids 100000-165535 $USER` | `winget install RedHat.Podman`, then `podman machine init` and `podman machine start` | 6.1.4, rootless ✓ |
| Xcode Command Line Tools | phase 4, macOS only | n/a | n/a (`xcode-select --install` on the Mac) | n/a |
| VS Build Tools (MSVC) | phase 1 (S5), Windows only | n/a | Run the Build Tools bootstrapper (from visualstudio.microsoft.com → Downloads → Build Tools) with `--config containers\windows\buildtools.vsconfig --passive --wait`. CI adds the same components to its preinstalled Visual Studio with `setup.exe modify --config` (§12); a winget command is unverified until a Windows machine is available (S3) | n/a |

Everything else comes from `pixi install`: compilers, XMake, debuggers, clang tools, Python and git-cliff. This includes the msvc-wine toolchain, which is downloaded inside the container. Host copies of GCC, Clang, XMake, gdb or Wine can stay installed. They're ignored, because `pixi run` puts the environment first on PATH.

### 5.1 Development environment (Pixi, on the host)

**Host prerequisites:** see §5.0.

**Setup:**

1. `pixi install` creates `.pixi/envs/default` from `pixi.lock`.
2. `pixi run project_n setup` sets the clone up once: the commit hooks (message and format checks) and Git LFS's filters, run through Pixi, in the clone's local config, then fetches the LFS files ([0001.1](0001.1-git-lfs.md)). `doctor` reminds you if it's missing.

**Daily loop:**

1. Open the folder in your editor. VS Code reads the committed `.vscode/settings.json`, which points the clangd extension at the pinned `.pixi/envs/default/bin/clangd` (its formatting and clang-tidy checks are built in at the same version; Windows hosts adjust the path, §4 notes); point the debugger, and other editors' clangd and clang-format, there, or start the editor from `pixi shell`.
2. `pixi run project_n build --preset linux-clang` builds into `build/<preset>/<mode>/` and writes `build/compile_commands.json`, which `.clangd` reads.
3. Run or debug the game from its stable path, `build/<preset>/<mode>/bin/<target>`, or use `pixi run project_n run --preset linux-clang --debug`.
4. `pixi run project_n test --preset linux-gcc` runs the tests.
5. `pixi run project_n check` runs the merge gate (§8).

**Notes:**

- conda-forge's Linux compilers build against their own glibc sysroot, not the host's headers, so the host distro doesn't leak into builds. Spike S4 confirms that XMake picks up these triplet-prefixed compilers.
- The game runs directly on the host and uses the host's GPU drivers through the standard Vulkan and GL loaders.

### 5.2 `project_n-linux` image (Linux artefacts and container checks)

- **Base:** Ubuntu 26.04 LTS, **pinned by digest**, with apt pinned to a snapshot date (`apt-get update --snapshot`). It provides only a shell, libc, download tools and Pixi (exact release, checksum-verified).
- **GNU coreutils:** Ubuntu 25.10+ defaults to uutils coreutils, whose `ln -sf` and `install` break libtool installs ("Already exists"; libX11 failed in S6). The image swaps in GNU coreutils with Ubuntu's own `coreutils-from-gnu` package.
- **Build context:** the repository root, filtered by `containers/.containerignore` (passed with `--ignorefile`), which admits only the files the image copies (`pixi.toml`, `pixi.lock`, `tools/env/activate.sh`), so the multi-GB `.pixi/` and `build/` never reach Podman.
- **Build:** `pixi install --locked` into a detached environment path outside `/src`, so the bind-mounted repository's `.pixi/` doesn't collide with the host's.
- **Linking:**
  - The glibc baseline is **2.28**, from the conda-forge sysroot, not from Ubuntu's glibc. It covers distros from about 2019 onward: RHEL 8, Ubuntu 20.04, Debian 10.
  - The C++ runtime is linked statically.
  - Nothing may be linked from the Pixi environment's shared libraries. Anything else the binary needs at runtime is either a common system library or ships with the game (O2).
  - `artifact` fails if `ldd` reports a library that resolves into the Pixi environment.
- **User:** a non-root `dev` user, run with `--userns=keep-id`.
- **Tag:** `project_n-linux:<hash of Containerfile + pixi.lock>`.

### 5.3 `project_n-msvc` image (Windows artefacts on Linux)

- **Base:** `FROM project_n-linux`, which provides the Pixi environment with XMake and Python (`vsdownload.py` runs with Pixi's Python).
- **Contents:** Wine 10.0, winbind and msitools from the same apt snapshot, and msvc-wine pinned by commit. No Microsoft files.
- **MSVC:** `project_n image` installs it once with `vsdownload.py --msvc-version 18.0 --sdk-version 10.0.26100 --architecture x64` plus msvc-wine's `install.sh`, run in the image, into `~/.xmake/project_n-tools/msvc-<hash of msvc.Containerfile>` on the host. Every windows-msvc container mounts that directory at `/opt/msvc`. Until phase 4 MSVC lived inside the image, which therefore couldn't be cached in a registry and was rebuilt (unpacking 3.9 GB) on every CI run.
- **XMake:** `xmake f -p windows -a x64 --toolchain=msvc --sdk=/opt/msvc`. XMake's msvc toolchain supports msvc-wine directly, so no custom toolchain is needed.
- **Wine prefix:** recreated as the image's last step with `wineboot -i`, then `wineserver -w`. Wine writes its registry only when `wineserver` exits, and an earlier `RUN` step that ran Wine ended first. That left a prefix without `HKCU\Environment`, so `%TEMP%` was undefined and every `cl.exe` call failed with D8037 "cannot create temporary il file" (S1). Ubuntu keeps `wineserver` in `/usr/lib/x86_64-linux-gnu/wine`, which the image adds to `PATH`.
- **Licence:** installing MSVC requires accepting its licence (`PROJECT_N_ACCEPT_MSVC_LICENSE=1`), and it never enters an image, so the image can be pushed (a unit test checks that no pushed image runs `vsdownload.py`). The Build Tools licence terms have been confirmed to fit the project, for both the container and native installs.
- **Tests:** Windows test binaries run under Wine.

### 5.4 Native Windows

- **Toolchain:** `vs_BuildTools.exe --config containers/windows/buildtools.vsconfig`, which installs a **versioned** MSVC component (for example `Microsoft.VisualStudio.Component.VC.14.50.*`).
- **Pinning:** XMake uses `--vs_toolset=<pinned>`.
- **Environment:** `pixi install` provides XMake, Python, the Clang tools and git-cliff from the `win-64` section of the same lock file.
- **Debugging:** native, using Visual Studio, RemedyBG, WinDbg or VS Code with cppvsdbg.

### 5.5 Windows host running containers

- Podman Desktop or `podman machine` with the WSL2 backend. The same commands work from PowerShell.
- **Gotcha (documented in `containers/AGENTS.md`):** bind-mounting an NTFS checkout into WSL is slow, so keep a clone inside the WSL filesystem for heavy container builds. `doctor` warns when it detects this.

### 5.6 Why not Windows containers?

- Podman has no Windows-container support.
- The alternatives (Docker on Windows Server, or containerd with nerdctl) add a second engine and multi-GB images, and they need Windows CI hosts.
- msvc-wine plus a pinned native toolset covers the same need.
- If S1 fails, the fallback is containerd with nerdctl on Windows, which is open source.

### 5.7 Native macOS

Implemented 2026-10-30 and verified on GitHub's `macos-26` (Apple Silicon) runners (S7).

- **Target:** Apple Silicon (`osx-arm64`) only. Intel Macs stop getting new macOS releases, so no universal binaries.
- **Toolchain:** the same LLVM 22.1.8 packages as Linux from the `osx-arm64` section of `pixi.lock` (`clangxx_osx-arm64` carries the full version there, Linux's only major.minor). The `pixi-clang` XMake toolchain picks the `arm64-apple-darwin20.0.0-` prefix on macOS hosts. lldb is the debugger; gdb doesn't support Apple Silicon.
- **SDK:** from the Xcode Command Line Tools (`xcode-select --install`, §5.0). conda's `sdkroot_env` package sets `SDKROOT` through `xcrun`. The SDK can't be pinned like a package, so `doctor` reports its version. `MACOSX_DEPLOYMENT_TARGET=13.0` (Pixi activation) sets the oldest supported macOS for clang and CMake alike.
- **XMake:** conda-forge has no `osx-arm64` build, so `project_n` downloads, for commands that use XMake, the upstream `xmake-bundle-v<version>.macos.arm64` for `set_xmakever()`'s version, checked against `XMAKE_MACOS_SHA256`, into `~/.xmake/project_n-tools/`. Adding `osx-arm64` to the conda-forge xmake feedstock would let the lock cover it again.
- **C++ runtime:** conda's libc++ as a **dylib**, shipped in the app bundle (`artifact` removes the rpath into `.pixi`, copies `libc++.1.dylib` into `Contents/Frameworks` and re-signs, since arm64 refuses binaries whose ad-hoc signature broke). Linked statically, as on Linux, it aborted every program at exit: libSystem loads the system libc++ anyway (through libobjc), and the two copies freed each other's memory. libc++abi is the system's, as for conda's own libc++. Only libc++ is linked from the env, by path: a `-L` into it let conda's libiconv shadow the SDK's.
- **Availability markers:** libc++ marks features by the macOS release whose *system* libc++ has them (`std::to_chars` needs 13.3). We always run conda's libc++, so `_LIBCPP_DISABLE_AVAILABILITY` turns the markers off.
- **Location rule:** `macos-clang` builds natively only on a macOS host; on Linux and Windows hosts, `project_n` refuses it with a pointer to CI, rather than falling back to a container. `check` and `build --preset all` skip it there and say so, so the gate stays runnable on every host; CI's macOS runner covers it.
- **App bundle:** `artifact` ships `dist/macos-clang/project_n.app` (`Contents/MacOS/project_n`, `Contents/Frameworks/libc++.1.dylib`, an `Info.plist` written with `plistlib`) next to the licence files. The minimum macOS in the plist is `MACOSX_DEPLOYMENT_TARGET`; the bundle identifier is a placeholder until O6. No icon yet, and a zip rather than a `.dmg`. XMake's `xcode.application` rule was rejected: it expects full Xcode for asset compilation and signs by itself.
- **Signing and notarisation:** open (O6, carried in 0002 §15). `rcodesign` (open source) can sign and notarise from Linux with an Apple Developer account.

---

## 6. Reproducibility controls

| What | Pinned by |
|---|---|
| Compilers, libc++, debuggers, clang tools, XMake, Python, git-cliff | `pixi.lock`, the same on the host and in both images |
| Linux glibc baseline for artefacts | `sysroot_linux-64 ==2.28` in `pixi.toml` |
| Container base and Wine | Ubuntu digest + apt snapshot date |
| MSVC + Windows SDK (container) | `vsdownload.py --msvc-version … --sdk-version …` |
| MSVC (native) | versioned `.vsconfig` component + `--vs_toolset` |
| C++ dependencies | `xmake-requires.lock`; `add_requires` with exact versions |
| Image identity | tag = hash of Containerfile + `pixi.lock` |
| Version | `set_version()` in `xmake.lua` + annotated git tag `vX.Y.Z`, both written by `release` |
| Artefact provenance | `dist/<preset>/manifest.json`: version, commit, image tag, `pixi.lock` hash, each file's sha256, and what `pixi.lock` doesn't pin: the MSVC/SDK versions msvc-wine used, or the macOS SDK. `artifact` refuses uncommitted changes and starts from an empty build directory |

### 6.1 Pinning policy

Everything that affects build output is pinned exactly. Changing a pin is a deliberate commit (`build(env)` or `build(containers)`), done with the `bump-toolchain` skill.

| Layer | How it's pinned |
|---|---|
| Pixi packages | Every direct dependency in `pixi.toml` uses `==X.Y.Z`. No `*` and no ranges. `pixi.lock` pins exact builds, including transitive dependencies |
| LLVM | All LLVM packages share one version (§7.1 rule 9) |
| XMake | `xmake ==X.Y.Z` in `pixi.toml`, plus `set_xmakever()` in `xmake.lua` |
| C++ dependencies | Exact versions in `add_requires`, plus the committed `xmake-requires.lock` (phase 2 confirms the lock also records the xmake-repo commit) |
| XMake package builds | A separate package directory per `pixi.lock` (§7.1 rule 11) |
| Container images | Base by digest, Pixi binary version, apt snapshot date, msvc-wine commit, and exact MSVC and SDK versions |
| Native MSVC | Versioned `.vsconfig` components plus `--vs_toolset` |

**Not pinned exactly, on purpose:**
- **Host tools** (Pixi, Podman, Git) come from the host's package manager and update with it. `pixi.toml` sets `requires-pixi = ">=0.83"`, which Pixi checks itself; Podman and Git have no minimum yet. Exact pins would break on every system update.
- **GPU drivers and the display stack** belong to the host at runtime.

Git LFS isn't a host tool: `git-lfs ==3.8.1` is a Pixi package like the others, and git reaches it only through the filters and hook `setup` writes ([0001.1](0001.1-git-lfs.md)), so a host's own `git-lfs` is never used.

Known gaps, to be closed later if they matter:

- Packages are downloaded at install time, so a fully offline build would need mirrors.
- msvc-wine's Microsoft CDN downloads can disappear, so CI caches the MSVC payload.

---

## 7. XMake configuration

- **`xmake.lua`** sets:
  - `set_languages("c++23")`
  - `set_version("x.y.z")`
  - the highest warning level, always as errors (§7.1 rule 15)
  - `set_policy("package.requires_lock", true)`
  - `set_xmakever(...)`
  - the toolchain definitions and the host lockdown described in §7.1
- **Build directories:** native builds use `build/<preset>/<mode>`, and every container build (container checks and `artifact`) uses `build/container/<preset>/<mode>`. `artifact` then copies the binary to `dist/<preset>/`, with `assets/` beside it (in the macOS bundle, `Contents/Resources/assets/`; 0002 §9); every build copies `assets/` next to its binary too.
- **Config isolation:** `XMAKE_CONFIGDIR` sits next to each build directory, so native and container configurations never overwrite each other.
- **Package cache:** native builds use `~/.xmake`, and container builds use the named volume `project_n-xmake-cache`, or the directory `PROJECT_N_XMAKE_CACHE` names (CI caches it).
- **IDE integration:** each native build refreshes `build/compile_commands.json`, which `.clangd` (`CompilationDatabase: build`) reads.
- **First build cost:** every dependency is built from source once per toolchain, including SDL3's X11/Wayland stack. That took about 15–25 minutes per toolchain in S4. The results are cached in `~/.xmake/packages` (or the container volume), and later builds reuse them.

### 7.1 Toolchain and build rules

Each rule below fixed a concrete failure or host leak (most found in S4) or records a build decision. `containers/AGENTS.md` and `tools/AGENTS.md` carry the one-line versions.

**Toolchains**

1. **Custom toolchains `pixi-gcc` and `pixi-clang` are defined in `xmake.lua`.** They set `cc`, `cxx`, `ld`, `sh`, `ar`, `strip` and `as` to the `x86_64-conda-linux-gnu-*` tools. XMake's built-in `--toolchain=gcc`/`clang`, with or without `--cross` or `--sdk`, **silently uses the host's `/usr/bin` compilers**. The toolchain asserts that `CONDA_PREFIX` is set, so running outside `pixi run` fails loudly.
2. **`pixi-clang` adds `-stdlib=libc++` and `-L$CONDA_PREFIX/lib`.** libc++ lives outside the sysroot's search path.

**Static C++ runtime**

3. **The static runtime is linked on the project's own targets, never in the toolchain.** Autotools passes XMake's link flags to dependencies' shared libraries too, which broke them.
   - All presets: `add_ldflags("-static-libstdc++", "-static-libgcc")`.
   - Clang additionally: `-Wl,--whole-archive,$CONDA_PREFIX/lib/libc++abi.a,--no-whole-archive -lpthread`. Clang's `-static-libstdc++` adds libc++ but not libc++abi, and whole-archiving makes link order irrelevant.
4. **conda's GCC hard-codes `-rpath <env>/lib` in its built-in link settings.** No flag can turn it off, so `artifact` runs `patchelf --remove-rpath`. Native development builds keep the rpath, which is harmless there.

**Host lockdown**

5. **No library dependency may resolve from the host.** `add_requireconfs("**|<build tools>", {system = false})` makes every library come from xmake-repo. Without it, XMake used pacman's `fmt`, `libx11`, `libffi` and others. `"*"` alone covers only top-level requires.
   - Build tools are excluded from the rule so they can come from Pixi.
   - In S4 XMake still built most tools itself (Python, CMake, meson, ninja, bison, m4). Since phase 2 it uses Pixi's for all of them: checked 2026-10-30, the package directory holds only empty bookkeeping entries for the tools, and the build logs run `.pixi/envs/default/bin/cmake`. The exclusions stay; without them XMake would build its own tools again.
6. **Pixi's activation env is overridden on linux-64** (`[target.linux-64.activation.env]`):
   - Clear `CFLAGS`, `CXXFLAGS`, `CPPFLAGS`, `LDFLAGS` and the `DEBUG_*` variants. The compiler packages export conda-build flags (`-O2 -march=nocona`, an rpath, `-isystem <env>/include`), and CMake-based package builds pick them up.
   - Set `PKG_CONFIG=pkg-config.bin` and `PKG_CONFIG_LIBDIR=/dev/null`. conda's pkg-config wrappers append the host's `/usr/lib/pkgconfig` (the triplet wrapper does this when `CC` is Clang) and the environment's own `.pc` files. An empty `PKG_CONFIG_LIBDIR` counts as unset, hence `/dev/null`.
   - Set `PKG_CONFIG_PATH_FOR_BUILD=$CONDA_PREFIX/share/pkgconfig:$CONDA_PREFIX/lib/pkgconfig`. XMake always runs meson in cross mode, and this is how meson finds build-machine tools such as `wayland-scanner`. Target libraries are unaffected.
   - Set `CC_FOR_BUILD`, `CXX_FOR_BUILD` and `AR_FOR_BUILD` to the `x86_64-conda-linux-gnu-*` tools. In cross mode meson also needs a build-machine compiler and `ar`. Without `AR_FOR_BUILD` it silently used the host's `/usr/bin/ar`, which surfaced only in the clean container (S6). Setting all three also stops the compiler activation scripts' order from deciding which compiler is used.

**Package fixes**

7. **Local package overrides fix xmake-repo packages that only build because the host fills a gap.** Phase 2 moves them into an in-repository package repository (`xmake/repo/`, registered with `add_repositories`), and each one is offered upstream:
   - `libsdl3-wayland` inherits `libsdl3` and adds `libxkbcommon` and `libglvnd` (for `egl.pc`). Without them SDL **silently** builds without Wayland.
   - `libxkbcommon-fixed` inherits `libxkbcommon` and adds `libxml2`.
   - `tracy-libdl` inherits `tracy` and links `libdl` on Linux: its client calls `dladdr`, which glibc keeps in libdl before 2.34, so the link failed against the 2.28 sysroot.
   - `libsdl3_ttf-wayland` inherits `libsdl3_ttf` and depends on `libsdl3-wayland` instead of `libsdl3`: the original would build and link a second SDL beside the game's ([0002.4](0002.4-ui-and-text.md) §3). Its load script replaces the base's, as a dependency can't be taken back; `xmake.lua` pins the nested SDL to the game's version.
   - `harfbuzz-msvcwine` inherits `harfbuzz` and fixes its meson build for windows-msvc from a Linux host (msvc-wine): XMake's cross file names no archiver for Windows, so meson took `$AR`, conda's GNU `ar` (Pixi's activation sets it), whose archives MSVC's linker rejects (LNK4003); the override points `AR` at msvc-wine's `lib.exe`. And XMake renames meson's static `lib*.a` to `*.lib` only for backslash paths, so the override renames them itself.
   - `quill-wine` inherits `quill` and also accepts `ERROR_CALL_NOT_IMPLEMENTED` when Quill asks Windows whether a log file's directory is case-sensitive: Wine (and so Proton) answers that, and Quill refused to create the file sink.

**Debuggers**

8. **gdb pretty-printers:** `tools/debug/gdbinit` registers the libstdc++ printers from `$CONDA_PREFIX/share/gcc-*/python`. gdb never auto-loads them, because libstdc++ is linked statically. `tools/env/activate.sh` appends a `source` line for it to `$CONDA_PREFIX/etc/gdbinit` (the system init file this gdb reads on every start, which the gdb package already uses), replacing any stale line, so the terminal, editors and the container all get it without per-user setup. Verified in S4: `std::vector of length 4, capacity 4 = {1, 2, 3, 4}`.
9. **lldb's libc++ formatters are compiled in and follow libc++'s internal layout.** lldb 22 shows libc++ 22 containers but not libc++ 23 ones (verified in S4). All LLVM packages (Clang, libc++, lld, clang-tools, lldb) must therefore share one version: the newest one for which conda-forge ships *all* of them. **Decided 2026-10-29: LLVM 22.1.8.**

**Running XMake**

10. **`project_n.py` doesn't pipe XMake's output through filters.** In S4, two piped `xmake f` runs stalled with no child processes while holding package locks, and file-redirected runs never did. The cause is unconfirmed. XMake writes to the terminal, and to a log in the build directory when needed.

**Package cache**

11. **XMake's package cache is keyed on the toolchain *name*, not the compiler version.** After the LLVM 23 → 22 switch, it silently reused packages built with Clang 23. `project_n.py` therefore sets `XMAKE_PKG_INSTALLDIR=~/.xmake/project_n/<hash of pixi.toml + pixi.lock>/packages` for every XMake call, on every host (until phase 4 the Linux-only activation script did, so Windows shared one directory). `pixi.toml` is included because activation variables (rule 6) change builds but aren't in the lock. Any change to the environment starts a fresh package directory, and `project_n clean --packages` removes old ones.

**MSVC**

12. **MSVC 14.50 has no `/std:c++23`.** It warns (D9002), ignores the option and compiles as **C++14**. `/WX` doesn't make D9002 fatal, and XMake's flag check accepts it. `xmake.lua` therefore passes `/std:c++23preview` on Windows instead of `set_languages("c++23")`. To catch any future silent downgrade on any compiler, the project's core header carries a guard: `#if` on `__cplusplus` (or `_MSVC_LANG`) `<= 202002L` → `#error`. S1 verified that this fails under C++20 and passes with `/std:c++23preview`.

13. **Windows links the C++ runtime statically** with `set_runtimes("MT")`, matching Linux (O4). Players need no Visual C++ Redistributable. XMake passes the runtime to packages and includes it in their cache key, so dependencies always match.

**Package installs**

14. **`xmake f` runs with `-v`, which makes XMake install packages one at a time (otherwise 4 at once).** For SDL3, XMake requests libxcb and libx11 twice, once as a private dependency. The two requests share one build hash, so they install concurrently into the same directory and corrupt each other ("install: … No such file or directory", phase 2). Every spike run that succeeded used `-v`. This is a `shortcut:` in `project_n.py`, to drop once XMake de-duplicates these requests (to report upstream).

**Warnings**

15. **Every build uses the highest warning level, always as errors**, not just in `check`: `set_warnings("everything", "pedantic", "error")`. That's `-Weverything` for Clang, `-Wall -Wextra -Wpedantic` for GCC (`-Weffc++` is off: it comes with "everything", its useful items are covered by `cppcoreguidelines-*` and Clang's `-Weverything`, and its member-initialiser item demands a `{}` that clang-tidy calls redundant; the user, 2026-11-17, after 5b1 and 5b2), and `/Wall /WX` for MSVC. The only exclusions report on the compiler rather than our code. For Clang, the C++98 and pre-C++20 compatibility groups, and padding (`-Wpadded`, as MSVC's C4820; added with 0002 phase 1, whose plain structs mix `bool` and `u64`; kept by the user's call, 2026-11-05). For MSVC, `/Wall`'s codegen notes: padding (C4820), inlining (C4710/C4711), unused inlines removed (C4514), Spectre mitigation points (C5045), and copy or move members implicitly deleted (C4625, C4626, C5026, C5027; added in 0002 phase 3, whose move-only aggregates must keep their designated initializers). Measured on the hello window before the exclusions: Clang 6 warnings (all compatibility), GCC 0, MSVC 15 (all C4820, all in SDL headers).
16. **Dependencies never produce warnings.** GCC and Clang see package headers through `-isystem`. MSVC uses `/external:anglebrackets /external:W0`, because XMake's own `/external:I` paths don't match under msvc-wine. Our headers use `"..."` and libraries `<...>`, which is what makes this work: with C4820 re-enabled, SDL's headers produced 0 warnings, against 15 before. clang-tidy reports only headers matching `HeaderFilterRegex` (`src/`) and skips system headers. The compile databases keep `-isystem` (`--lsp=clangd`): XMake otherwise writes `-I`, and clangd and clang-tidy then reported library headers and their macros as ours. `lint` ignores only the clang-tidy findings listed in `IGNORED_FINDINGS` (`project_n.py`), as (library header, check) pairs: the analyzer reports a path that starts in our code where it ends, and clang-tidy keeps those. Usually that is our misuse of the library, which fails; the list holds the false positives, now one in Quill's `InlinedVector` (2026-10-31). A clang-tidy crash always fails. `readability-function-cognitive-complexity` ignores macros (`IgnoreMacros`, the user's call, 2026-10-31): it counted the branches inside library macros, such as Quill's, at every call. In clangd only, headers are compiled with `-Wno-unused-macros` (`.clangd`, the user's call, 2026-10-31): clangd analyses an open header as the file being compiled, so every macro meant for the files that include it was reported unused.

**Sanitizers**

17. **Sanitizers are available on request, never part of the gate:** `project_n build|test|run --sanitizer <name>`, or `check --sanitizers` for the full matrix. Support per preset is `SANITIZERS` in `project_n.py`: GCC and Clang have address, undefined, thread and leak, and MSVC has address only, since it has no others. Each sanitizer builds into `build/<preset>/<mode>-<sanitizer>`. The rules, each from a failure in phase 2:
    - **Set per target** by a `sanitizer` rule, not with a project-level policy. XMake passes a project-level sanitizer to every package, and `asan = false` in `add_requireconfs` can't stop it: a dependency's `false` is replaced by its parent's value. Wayland's shared library then failed to link instrumented. Dependencies stay uninstrumented, which means no package rebuilds, with one exception below.
    - **yaml-cpp is instrumented in AddressSanitizer builds on libc++** (linux-clang, macos-clang; `asan = true` on its own require, which has no dependencies for the value to reach). An uninstrumented C++ package isn't free of false positives there: libc++ marks a `std::vector`'s spare capacity as poisoned, and the linker may hand the package our instrumented copy of a vector's growth path (it carries no ABI tag, unlike the inline members, whose tag differs between the two builds by hardening mode) while its own inlined `push_back` stays uninstrumented. The package then writes elements the marks never see, and the next growth's copy reads them as a container overflow. The `yaml` fuzz target hit this in yaml-cpp's `ScanDirective` from chunk 4b on (a `%TAG` directive whose parameters outgrow their vector's first capacities: seed `directive_params`); whether a build shows it depends on which copy the linker keeps, so it came and went between builds. Instrumenting yaml-cpp keeps container-overflow detection in our code (turning it off, `detect_container_overflow=0` or `__SANITIZER_DISABLE_CONTAINER_OVERFLOW__`, would lose it), and the fuzzer now also catches memory errors inside the parser of untrusted text. GCC's libstdc++ annotates no vectors by default and MSVC's annotations are off, so those builds keep the plain package. `xmake-requires.lock` holds both variants, though a build requires only one: XMake drops the other from its platform's section, and `project_n` writes back entries that were only dropped.
    - **The C++ runtime is linked dynamically in sanitizer builds.** Sanitizer runtimes replace parts of it, and the whole-archived static `libc++abi` collided with TSan's `__cxa_guard_*`. Clang gets an rpath to the environment, and conda's GCC adds its own.
    - **Findings fail the run:** `UBSAN_OPTIONS=halt_on_error=1` (UBSan only reports by default), and `xmake test --output-on-failure` shows the report.
    - **Verified on Linux:** with GCC 16.2 and Clang 22.1.8, each sanitizer passes a clean run and catches its bug class (heap-buffer-overflow, signed overflow, data race, leak), including through `project_n test`.
    - **MSVC ASan builds and links in the container but can't run under Wine.** Its interception hot-patches system DLLs, and Wine's start with CET `endbr64` prologues it can't patch. It runs on native Windows, which is unverified until S5. The ASan runtime is `clang_rt.asan_dynamic-x86_64.dll` even with `/MT`.
    - **MemorySanitizer is excluded:** it needs every library instrumented, libc++ included, and conda-forge ships no MSan-built libc++. Adding it means building an instrumented libc++ as a package.

**Optimised builds**

18. **LTO for our targets in `release` and `releasedbg`**, set per target by an `lto` rule for the same reason as rule 17: a project-level LTO policy reaches every package. Sanitizer builds skip it. Clang on Linux links with `lld`: the env's `ld` has no LLVMgold plugin, and XMake's flag probe (without `lld`) silently dropped `-flto=thin`, so the rule forces both flags. MSVC gets `/GL` and `/LTCG`, plus `/experimental:deterministic` (cl and link): without it LTCG reordered `.rdata` constants between two clean builds (bisected 2026-10-30 against PCH, symbols and CFG; `/CGTHREADS:1` didn't help).
19. **Precompiled headers:** `src/pch.hpp` for the game, `tests/unit/pch.hpp` for the test and fuzz targets (`set_pcxxheader`). Each holds every standard header its target's sources use: `.cpp` files never include a standard header themselves (the user's call, 2026-10-31; `lint` fails on one), while headers still include everything they use. Each is built once per build folder, not once per target (2026-11-16: 17 per folder had grown to 13.6 GB across the build trees): an owner target (`game_pch`, `test_pch`; rule `shared_pch_owner`, fenced with `build.fence` so nothing that depends on it compiles first) builds it and holds the flags its users share, and every user (rule `shared_pch`) takes the owner's file instead of building its own; the targets' flags agree because the values one target needed as defines live in a generated header (`src/build_info.hpp.in`). Toolchains outside `SHARED_PCH_TOOLCHAINS` in xmake.lua (Clang and GCC share; MSVC doesn't, as `cl` refuses a precompiled header for any `/D` (C4605) or `/I` (C4599, which also checks their order) its build lacked, and every module but `game` adds a private package's or inherits SDL's from `platform`: sharing would mean every package's flags on the owner, undoing the modules' private packages, or silencing the two warnings that are the only check a precompiled header matches its source), and the fuzz targets (`-fsanitize=fuzzer` changes their flags), keep one per target. GCC finds the shared `.gch` beside XMake's wrapper header through `-I` and `-include`; a define the header never reads leaves the `.gch` valid (GCC's own rule), and any mismatch GCC does reject fails the build on `-Winvalid-pch`, which names the cause. clang-tidy and clangd see the PCH through the compile database's `-include`. doctest's `main.cpp` defines `DOCTEST_CONFIG_IMPLEMENT` itself, because `DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN` implies it only on doctest.h's first inclusion, and the PCH has already included it.
20. **Release builds keep debug info**, split off by XMake (`objcopy --only-keep-debug` into `.sym`, `dsymutil` into `.dSYM`, MSVC's `.pdb`) next to the stripped binary. `.sym` files are bit-identical between builds; an MSVC `.pdb`'s bytes are not (its internal layout varies), but it still matches its binary through the content-derived GUID `/Brepro` writes. `artifact` copies it to `dist/<preset>-symbols/`, which is kept with the release for crash reports and never shipped. It also zips both directories (`dist/project_n-<version>-<preset>[-symbols].zip`) for the GitHub release.
21. **Hardening:** shipped Linux binaries are PIE with full RELRO (`-z relro -z now`), `-fstack-protector-strong` and `_FORTIFY_SOURCE=2` (3 needs glibc 2.33 headers; the baseline is 2.28); MSVC adds Control Flow Guard (`/guard:cf`, not in sanitizer builds). Debug builds bounds-check the standard library: `_GLIBCXX_ASSERTIONS`, libc++'s extensive hardening mode, `_MSVC_STL_HARDENING`. None changes the ABI, so packages need no rebuild.
22. **Profiling with Tracy:** the `tracy-libdl` package (xmake-repo's `tracy` plus `libdl`, rule 7) collects in `releasedbg` (optimised, with symbols) and compiles to empty macros and an empty library everywhere else, so shipped builds contain none of it. It listens on localhost only. Both variants (`tracy_on`, `tracy_off`) are required in every mode and the target picks one: with one mode-dependent requirement, `xmake-requires.lock` held only the variant of the mode configured last. The viewer must speak the client's protocol, so `pixi.toml` pins `tracy-profiler-gui` and the recorder `tracy-profiler-capture` to the same version, in a separate `profiler` environment: its GUI libraries (X11, EGL, dbus) in the default environment would be visible to package builds. Its Linux and macOS builds need `libcapstone` 6, which conda-forge publishes only under the `capstone_dev` label (2026-10-30). `profile` records from the command line because a click into the viewer takes the game's focus, and the game pauses itself without it (0002 §6): it runs `tracy-capture` beside a `releasedbg` game started with `--quit-after N`, which quits as on a quit request on every host, and the recorder stops when the game disconnects.
23. **Coverage:** XMake's `mode.coverage` (GCC's `--coverage`) on `linux-gcc`, run by the tests, reported by `gcovr` for `src/` only into `build/coverage/`. Counts from earlier runs are deleted first.
24. **Fuzzing:** libFuzzer targets in `tests/fuzz/`, built only for `linux-clang` with AddressSanitizer (fuzzing needs a sanitizer to catch memory errors, and sanitizer builds already link the C++ runtime dynamically, rule 17). There each target replays its committed seeds as a test, so `check --sanitizers` keeps them building and passing. `fuzz` writes new inputs and crash files to `build/fuzz/<target>/`.
25. **API reference:** Doxygen from `docs/Doxyfile` into `build/docs/`, from the headers only: every `src/` header starts with a `/// @file` comment and every public class, function, member, variable and enum it declares carries a Doxygen comment, and `lint` runs Doxygen over the changed headers so a missing or broken one fails the gate. The `@file` comment is required because Doxygen reports undocumented free functions, variables and enums only in a documented file (private members and anonymous namespaces are exempt, Doxygen's defaults). Comments in `.cpp` files only explain why or a complexity, never what the code does; that one is the reviewer's to check. Each module of 0002 §4 defines a `@defgroup` in `src/<module>/module.dox` and each header's file comment joins it with `@ingroup`, so the reference is grouped by module.
26. **Unity builds were removed (2026-11-17):** the rule agreed before measuring kept them only for cold builds at least 25% faster and one-file rebuilds at most 10% slower. Cold builds came out 3–27% faster, only linux-clang debug past 25% (GCC release barely moved: its time is the LTO link); no one-file rebuild got more than 4% slower; and GCC couldn't build with them at all (`-Wsubobject-linkage` on pimpl `Impl` structs holding anonymous-namespace types). The gain didn't justify the clashes between names in anonymous namespaces that batches caused.
27. **No dependency in a header:** `src/` headers include only the standard library and our own headers; SDL, Tracy, platform headers and every other third-party one stay in `.cpp` files behind our own types (a pimpl or an opaque handle), and headers don't forward-declare their types. That keeps each library replaceable and out of every including file's build. `lint` fails on an include in a changed header that is neither a standard header (a bracketed name with no directory or extension) nor a file in `src/`; forward declarations are the reviewer's to catch. The one exception is a facade (`FACADES` in `project_n.py`, rule 28): it includes its own library and nothing else. The precompiled header follows the rule too, so SDL left it. Headers under `src/<module>/internal/` may include that module's libraries (0002 §4), so wrappers shared by its `.cpp` files have a home; `lint` fails when anything outside the module includes one, and when a module includes a module above it (`MODULES` in `project_n.py`).
28. **Logging and profiling through one facade each:** Quill (header-only) logs asynchronously: a call copies its arguments into a queue and a background thread formats and writes them, so logging stays cheap on the game thread. `src/core/log.hpp` (`PN_LOG_DEBUG`, `PN_LOG_INFO`, `PN_LOG_NOTICE`, `PN_LOG_WARNING`, `PN_LOG_ERROR`, `PN_LOG_CRITICAL`) and `src/core/profile.hpp` (`PN_PROFILE_ZONE()`, `PN_PROFILE_FRAME()`) are the only headers that include Quill and Tracy (`FACADES`, rule 27), so either library is replaced in one file. They are macros because each call site needs its own source location in a static, which both libraries build at compile time. `profile.hpp` stubs the disabled macros with `static_cast<void>(0)`: Tracy's are empty, which leaves an empty statement (`-Wextra-semi-stmt`). Info and above go to the console; everything from Debug up goes to `project_n.log` in the per-user data folder (`SDL_GetPrefPath`, then `logs/`): always writable, even for a game installed read-only, and never inside the repository (`logs/` and `*.log` are gitignored as a guard). Each start begins a new file and keeps the previous 9: Quill's rotating sink rotates on creation, in append mode, the only mode in which earlier runs' files count towards the limit. SDL's own messages go to the same logger at the matching level. Before `Start()` the macros write to the console only, so an early message is neither lost nor a null dereference, and later `Start()` calls change nothing. Log lines report outcomes (what was chosen, what happened, what failed and why), never code steps or internals. MSVC needs `/Zc:preprocessor`: its traditional preprocessor forwards `__VA_ARGS__` as one argument. `log.cpp` disables C4868 around Quill's includes: link-time code generation reports it from Quill's templates, where `/external:W0` no longer applies. Doxygen documents the profiling build (`PREDEFINED = TRACY_ENABLE`). `lint` fails on any other output in `src/` (`std::print`, iostreams, `printf`, `puts`, `SDL_Log`) and on a Quill or Tracy include outside a facade and its `.cpp`; EnTT and enkiTS have the same kind of facade, `src/core/ecs.hpp` (0002 §7.1) and `src/core/jobs.hpp` (0002 §7.5, whose header hides enkiTS behind a pimpl), and the same check; a per-frame function without a zone is the reviewer's to catch.
29. **Sized number types:** `src/core/types.hpp` defines `i8`–`i64`, `u8`–`u64`, `f32` and `f64`, and all code uses them instead of the built-in number types (the user's call, 2026-10-31), so a value's size is the same on every platform and visible where it is declared; `static_assert`s pin `f32` and `f64` to 32- and 64-bit IEEE 754. The precompiled headers include it. `int main(int, char**)` keeps the signature the standard fixes, and `std::size_t` stays for sizes and indices. `lint` fails on a built-in number type or a `std::` fixed-width name anywhere else in `src/` and `tests/` (comments and strings aside).

---

## 8. Build tool: `tools/project_n.py`

Constraints:

- **Single file, stdlib only.** It is run through the Pixi task `project_n`.
- **Thin.** It orchestrates XMake, Podman, git, git-cliff, gh (`publish`) and the tools pinned in the Pixi environment (gcovr, Doxygen, clang-format), and anything those tools already do stays there.
- **Mechanical steps live here.** Skills call these commands instead of embedding shell sequences (§10.4).

| Command | Does |
|---|---|
| `setup` | Once per clone: sets `core.hooksPath` and Git LFS's filters (through `pixi run git-lfs`) in the local config, then `git lfs pull` ([0001.1](0001.1-git-lfs.md)). `check` refuses a clone without them. |
| `doctor` | Checks Python and the Pixi environment's XMake, the clone's setup (hooks, LFS filters, LFS files downloaded), Podman, images and the MSVC install, the Windows toolset, the macOS SDK and the WSL path gotcha. Pixi itself syncs the environment to `pixi.lock` on every `pixi run`, and CI's `locked: true` rejects a lock that doesn't match `pixi.toml`. For each missing tool, prints the §5.0 install command for the current OS. Never installs anything. |
| `build --preset P [--mode M]` | Native build and refreshes `build/compile_commands.json`. |
| `test --preset P [--mode M] [--suite T [--test N]] [-- <doctest args>]` | Runs `xmake test`. With `--suite T` (or `--target`) alone, runs `xmake test T/*`: the suite's file tests (one per test file, plus `rest`) in parallel; with `--test` or doctest arguments, runs that test executable once and forwards them, for example `--test-case=*physics*`; a target that is no suite (`headless_bench`) always runs its executable. `--test N` is short for the cases of the test file N names, else the cases with N in their name. |
| `run --preset P [--mode M] [--debug]` | Builds and launches the game natively. `--debug` launches it under gdb or lldb (`xmake run -d`). |
| `check [--container]` | The merge gate: `selftest`, `commit-check` on unpushed commits, `fmt --check` and `lint` of the diff, then build and test for every preset, plus one `releasedbg` build, the only mode that compiles Tracy's zones (rule 22). The pre-commit hook checks formatting at each commit, which also reaches people who never run `check`, so `check` refuses to run without the hooks enabled. `check`'s own format check covers commits the hook never sees: git runs no pre-commit hook for `rebase --continue` or `cherry-pick`. It runs natively where possible, and `--container` runs everything in the images. |
| `artifact --preset P [--reuse-build]` | Clean-room release build in the preset's container (committed sources only, empty build directory), plus the Linux dependency check (§5.2). Writes `dist/<preset>/` and `manifest.json`. `--reuse-build` packages the release build an earlier `test --mode release` left instead, on a CI branch push only (`macos (release)`); on `main` and tags it is refused and the clean room rebuilds. |
| `release [--dry-run \| --tag]` | Requires a clean `main` that is up to date (it fetches, then refuses if `main` is behind). Runs `git cliff --bumped-version`, then on a new branch `release/vX.Y.Z` writes `set_version()`, regenerates `CHANGELOG.md` and commits `chore(release): vX.Y.Z`, for a pull request (§11.2). `--tag`, after that merged: refuses unless main's last commit is that release commit, then creates the annotated tag. `--dry-run` prints the changelog section and the version. |
| `publish` | Requires HEAD tagged `vX.Y.Z` (the version in `set_version()`) and all eight archives in `dist/` (each preset's game and `-symbols` zip), else refuses. Creates a draft GitHub release from them with the version's `CHANGELOG.md` section and the unsigned-build note; never publishes. CI's `release` job runs it on a tag. |
| `selftest` | Runs `tools/test_project_n.py`; first step of `check`. |
| `coverage` / `fuzz <target> [--time S]` | Test coverage of `src/` (rule 23) / one libFuzzer target (rule 24). Both run in the Linux image on other hosts. |
| `shaders` | Compiles `shaders/<name>.<stage>.hlsl` with DXC to SPIR-V and DXIL and with SPIRV-Cross to MSL, checks each stage's resources against SDL_GPU's binding layout, and writes `shaders/bin/` and a generated header in `src/gfx/generated/` (binaries and resource counts) and a manifest of the shader tools' pins and the files' hashes; `lint` fails when the manifest disagrees with `pixi.toml` or the files, on any host. Linux and Windows only (0002 §8.8, A10). |
| `atlas [--placeholders]` | Packs the sprites of `art/sprites.toml` (images in `assets/sprites/`) onto texture-array pages, reads each scene's sprites from `art/scenes.toml`, and writes the manifest `assets/manifest.yaml`, `src/core/generated/atlas.hpp` (the sprite names only) and `art/atlas.sha256`, the hashes `lint` checks so a stale atlas fails; `--placeholders` first redraws the procedural art (0002 §8.7, §9). |
| `docs` / `profiler [file]` | The Doxygen API reference in `build/docs/` (rule 25) / the Tracy viewer from the `profiler` environment, live or on a saved capture (rule 22). |
| `profile [--seconds N] [-- <game args>]` | Builds `releasedbg`, runs the game for N seconds (default 10) and records it with `tracy-capture` into `build/profiles/<timestamp>.tracy` (rule 22). Native only. |
| `reference` | Pictures of fixed scenes against `tests/reference/` on Mesa's software Vulkan, from the `lavapipe` environment (0002 §8.9, S11). |
| `commit-check <msg-file> \| --range A..B` | Validates commit messages (§11). |
| `fmt [--check \| --staged]` / `lint [--fix]` (`--all`, `--range R`) | Runs clang-format and clang-tidy from the Pixi environment over the diff: on a branch every commit since it left `main`, pushed or not (a pushed commit isn't a checked one), on `main` the unpushed commits, plus uncommitted and new files. CI gets the same scope from the same code: a clone without a local `main` diffs against `origin/main`, and on `main` CI passes its pushed range in `PROJECT_N_COMMIT_RANGE`. `lint` runs clang-tidy on `src/` only, never on `tests/` (unit tests, their support headers, the fuzz targets; the user's call, 2026-11-30): on the changed `.cpp` files and, for a changed header none of them includes, on one unit that includes it (the `.cpp` beside it, else the one including the fewest of our files); a header only tests include is reported as reaching no unit. A task's lint, `check` and CI all lint this way. A diff fails only on findings in its changed files, on any line of them (a finding counts when it or one of its notes is located in one; a compiler error, and an error that names no file, always do), and prints how many others it left out; clang-tidy still analyses whole units, whose results are kept per unit whatever the range. It builds nothing: it configures the linux-clang debug folder and exports its compile database only when the build files, `pixi.toml`, the lock files, the activation script or the set of `.cpp` files changed. A change that can alter any file's result widens both to every file: `.clang-format`, `.clang-tidy` or `.clangd` at any depth, any `xmake.lua`, `xmake/repo/`, `pixi.lock`, `docs/Doxyfile`, or `project_n.py` itself (it holds the suppression rules). `--all` covers every file, and for clang-tidy every unit and every file of `src/`; it runs as the release check (the release skill), the only run that reports a finding in a file no diff changed, or one that shows only through another unit that includes a changed header (an analyzer path, a template's instantiation). `lint` also checks the changed `src/` headers' includes (rule 27) and runs Doxygen over them (rule 25), ruff when `tools/` changed and actionlint when the workflow changed. `lint` always passes `--warnings-as-errors=*`, so any finding fails `check`. `--fix` applies clang-tidy's fixes and reformats; whatever remains is fixed by hand before a branch is finished (root AGENTS.md). `fmt --staged` is the pre-commit hook: it checks the staged content of each staged source, as committed (a staged `.clang-format` at any depth, or `pixi.lock`, checks every source). |
| `image [--preset P]` / `shell --preset P` / `clean [--preset P] [--packages]` | Builds an image if missing / opens a debugging shell in a container / removes build directories (`--packages` also removes XMake package directories for locks other than the current one). |

Behaviour:

- **Container re-entry.** Container commands run `podman run … pixi run project_n <cmd>`. Inside the image, `PROJECT_N_IN_CONTAINER=1` is set, so the script runs XMake directly instead of starting another container.
- **Presets and allowed scopes** are dicts at the top of the file. They are the single source of truth.
- **Self-check.** `project_n selftest` (part of `check`) runs `tools/test_project_n.py`, which uses `unittest` to cover preset resolution, command assembly, commit validation and the release version and tag logic, with git-cliff stubbed.

Rejected alternatives:

- Shell scripts: two dialects to maintain.
- Make or Just: one more tool to install.
- XMake plugins: Podman orchestration in Lua is awkward.
- Pixi tasks alone: presets and container re-entry need real logic.

---

## 9. Testing strategy

- **Framework:** **doctest**, from `xmake-repo` with an exact version.
  - It compiles quickly, which matters for a large suite.
  - Each test executable has one `main`, from `DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN`.
- **XMake integration:** `add_tests()` on each test target, and `xmake test` runs them on every preset.
- **Layout:** `tests/unit/<area>/…` mirrors `src/`, with one test executable per area to keep link times down.
- **Where tests run:**
  - Day to day: in the native Pixi environment.
  - `check`: all presets.
  - `check --container`: Linux presets in `project_n-linux`, Windows under Wine.
  - Release gate: CI's native `windows` job on the release commit (release skill).
- **Sanitizers:** on request, per §7.1 rule 17.

---

## 10. Agent knowledge: AGENTS.md, skills and design docs

### 10.1 Three tiers, no duplication

| Tier | Holds | Loaded | Size rule |
|---|---|---|---|
| **AGENTS.md** | Facts an agent needs for *any* task in the area: map, commands, one-line rules, pointers to skills | Always, when working in that directory | Below the root: ≤ 8 KB (8,192 bytes), one line per rule, every line ≤ 300 characters; the root's process rules are the user's (exempt); `doctor --docs` checks |
| **Skills** (`.claude/skills/<name>/SKILL.md`) | *How* to do a specific job: steps, checklists, examples, detailed rules, gotchas for that job | On demand, when the task matches the skill's `description` | SKILL.md ≤ 200 lines (`doctor --docs` checks); longer reference material goes in a `references/` file inside the skill |
| **Design docs** (`docs/design/`) | *Why* something is the way it is; alternatives rejected | When changing the design | No limit; superseded rather than edited once accepted |
| **Agent briefs** (`.claude/agents/<name>.md`) | A subagent's role, what it may touch, and what it reports. Procedures and definitions stay in the skill it points to | When spawned, in a fresh context | ≤ 60 lines (`doctor --docs` checks); listed in root AGENTS.md under Agents |

**Rule:** a fact lives in exactly one tier. The other tiers link to it instead of restating it. When a rule in AGENTS.md needs more than one line of explanation, the explanation moves to a skill and AGENTS.md keeps the one-line rule plus `→ <skill>`. A fact about one function lives at that function (its Doxygen or a comment), not in an AGENTS.md.

### 10.2 Placement

| File | Covers |
|---|---|
| `/AGENTS.md` | Project map, canonical commands, global one-line rules, skill index, contract summary |
| `/containers/AGENTS.md` | Images and their roles, licence constraint, Linux linking rules, Podman/WSL gotchas |
| `/tools/AGENTS.md` | `project_n.py` rules (stdlib only, thin, presets and scopes as single source of truth), running its tests |
| `/src/AGENTS.md` | C++ conventions, and the rules across modules: SDL_GPU confined to `gfx`, the arena |
| `/tests/AGENTS.md` | doctest conventions, layout, running and filtering tests |
| `/src/gfx/AGENTS.md` | Rules true only in `gfx`: draw-order pointer, shaders and their generated header |
| `/src/game/AGENTS.md` | Rules true only in `game`: scenes, host state and the save layout, world generation, travel determinism, the world map's helpers |

Every directory with an AGENTS.md also has a `CLAUDE.md` containing only `@AGENTS.md`, except the root, whose `CLAUDE.md` lives in `.claude/` (`@../AGENTS.md`), which Claude Code also reads.

### 10.3 Root AGENTS.md draft

```markdown
# project_n: agent guide

C++23 game (headers, no modules), XMake, doctest. All tools come from Pixi (pixi.toml/pixi.lock).
Never use host compilers. Containers are only for artefacts and container checks.

## Map
- `src/` game and engine · `tests/` doctest suites · `tools/project_n.py` the only entry point
- `containers/` artefact images · `docs/design/` rationale. Read the relevant doc before redesigning anything.

## Commands
- `pixi run project_n doctor` | `build|test|run --preset linux-gcc|linux-clang|windows-msvc`
- `pixi run project_n check`: the merge gate. A change is done when it passes.

## Rules
- Commits: Conventional Commits; `feat`/`fix` only for game code; scopes from `SCOPES` in tools/project_n.py → git-commit skill
- History is linear: rebase, never merge commits.
- New C++ deps: exact version in `add_requires` and commit `xmake-requires.lock`. New tools: add to pixi.toml and commit `pixi.lock`.
- Don't call podman, xmake or git-cliff directly; use project_n.py.
- Missing host tool: run `doctor` and give the user its install instructions. Never install system packages yourself.

## Skills (.claude/skills)
- git-commit: writing commit messages, splitting changes, breaking changes
- agent-docs: editing AGENTS.md or skills, proposing new skills

## Keeping this true
Update AGENTS.md and skills in the same commit as the change that affects them.
Log non-obvious fixes under Gotchas. Propose a skill when a workflow repeats → agent-docs skill

## Skill candidates
| Workflow | Evidence | Proposed skill |
|---|---|---|

## Gotchas
```

Nested AGENTS.md files use the same skeleton without Skill candidates (Scope, Rules, Commands, Skills, Gotchas): root's table is the only one, so a proposal is found in one place. They are written in phase 2 with the code they describe.

### 10.4 Using skills well

The `agent-docs` skill encodes these rules:

1. **The description is the trigger.** A skill's front-matter `description` states *when* to use it, using the words a task would contain ("commit", "release", "bump gcc"). A vague description means the skill never loads.
2. **Procedures call commands.** A skill says "run `pixi run project_n release --dry-run`, then check X". It doesn't re-implement steps in shell. If a skill grows mechanical steps, they move into `project_n.py`, and the skill shrinks.
3. **Progressive disclosure.** SKILL.md holds the steps and the decisions an agent must make. Long tables, examples and templates go in `references/*.md` inside the skill, linked from SKILL.md.
4. **Each skill has an owning area.** A skill lists the AGENTS.md that points to it, and that AGENTS.md lists the skill in its Skills section. Adding or removing a skill updates both in the same commit.
5. **Skills are kept true too.** If following a skill fails or misleads, fix the skill in the same commit as the work, and add the failure under the skill's own Gotchas.
6. **Skills hold no secrets or machine-specific paths.** They are committed and shared.
7. **Creation needs approval.** Agents *propose* skills by adding a row to Skill candidates and telling the user. Only the two initial skills (§10.5) are created without that step, as part of phase 2.

### 10.5 Skill plan

**Created in phase 2.** Their content is already known:

| Skill | Owning AGENTS.md | Contents |
|---|---|---|
| `git-commit` | root | The full commit spec from §11: types, scope table pointer, rules, breaking-change criteria, fixup-and-rebase workflow, examples, how to split a mixed change |
| `agent-docs` | root | The three-tier rule (§10.1), the full self-update contract, the skill authoring rules (§10.4), AGENTS.md and SKILL.md templates, how to propose a skill |

**Created in phase 3,** once the commands exist and each procedure has been run once:

| Skill | Owning AGENTS.md | Contents |
|---|---|---|
| `release` | root | Choosing when to release, `release --dry-run` review, SemVer meaning for this project (§11.3), pushing tag and branch, attaching artefacts |
| `bump-toolchain` | containers | Every pin location (`pixi.toml` including the sysroot and the LLVM lockstep rule, Ubuntu digest and snapshot, msvc-wine versions, `.vsconfig`, `--vs_toolset`), the update order, `check --container`, commit type `build(env)` or `build(containers)` |
| `add-dependency` | root | `add_requires` with an exact version, updating the lock, Linux linking rules (§5.2), recording the licence, verifying all presets, `build(deps)` |

**Backlog**, proposed when the trigger is met:

| Skill | Owning AGENTS.md | Trigger |
|---|---|---|
| `fix-xmake-package` | root | ✅ **Created 2026-10-30** (trigger met in S4: two overrides). Covers: diagnosing a package that only builds with host files (find the hidden dependency in the failed build's log, check SDL-style silent feature drops), writing a `set_base` override in `xmake/repo/`, and preparing the upstream xmake-repo change. Propose for creation in phase 2 |
| `fix-bug` | root | ✅ **Created 2026-10-30** on the user's request: every `src/` bug is fixed test-first, with a small, contained, explicit test of that bug alone; tests are never deleted or loosened to go green |
| `review-branch` | root | ✅ **Created 2026-10-30** on the user's request: the pre-merge review by a fresh `branch-reviewer` subagent (`.claude/agents/`), a new one for every round; every finding blocks the merge; at most 3 rounds (5 until 2026-11-05: rounds 4 and 5 found smaller things at a reviewer's cost each), after which the user decides on the merge |
| `log-triage` (agent) | root | ✅ **Created 2026-10-30** on the user's request: finds the first real error in a long build, test or CI log and returns only the decisive lines, keeping XMake's package logs out of the main session (diagnosed by hand six times on 2026-10-30) |
| `bug-reproducer` (agent) | root | ✅ **Created 2026-10-30** on the user's request: writes the failing test for a `src/` bug from its symptoms alone, so the test describes the bug rather than the author's fix; it never edits `src/` |
| `add-unit-test` | tests | The first area with more than a handful of tests |
| `design-doc` | root | The second design doc (template, numbering, status lifecycle) |
| `new-subsystem` | src | After the architecture doc |
| `msvc-wine-triage` | containers | 5+ Wine/MSVC gotchas |
| `ci-failure` | (CI AGENTS.md) | Once CI exists |

---

## 11. Commits and versioning

This section is the specification for the `git-commit` and `release` skills. Once those skills exist they are canonical, and this section records only the decision.

### 11.1 Commit format

[Conventional Commits 1.0.0](https://www.conventionalcommits.org/en/v1.0.0/): `<type>[(<scope>)][!]: <description>`, then an optional body and footers.

| Type | Use for |
|---|---|
| `feat` / `fix` | Game or engine behaviour (`src/`) only, so the changelog lists what players get |
| `perf` | A performance change with no behaviour change |
| `refactor` | A code change that is neither a fix nor a feature |
| `test` | Tests only |
| `build` | `xmake.lua`, `pixi.*`, `containers/`, `tools/`, dependencies, including tooling features and fixes |
| `ci` | CI configuration |
| `docs` | Docs, design docs, AGENTS.md, skills |
| `style` | Formatting only |
| `chore` | Anything else, including release commits |
| `revert` | Reverts. The body names the reverted commit's hash |

**Scopes** are optional, but when present they must be in `SCOPES` in `tools/project_n.py`. The initial set is `repo`, `env`, `containers`, `tools`, `xmake`, `deps`, `tests`, `design`, `agents` and `release`. The architecture doc adds one scope per `src/` subsystem. A new scope is added in the same commit that first uses it.

**Enforced by `commit-check`:**

- known type, known scope or none
- header at most 72 characters, lowercase imperative description, no trailing period
- blank line before the body
- breaking changes marked with `!` or a `BREAKING CHANGE:` footer
- `fixup!`/`squash!` allowed locally, rejected by `check` and in CI ranges
- merge commits rejected

**Convention only:** wrap the body at 72 characters, and make one logical change per commit.

### 11.2 History

- Linear history.
- Feature branches rebase onto `main` and merge only by GitHub's rebase merge of a pull request.
- Use `git commit --fixup` plus `git rebase --autosquash` to tidy a branch before merging.
- `main` takes changes only through pull requests with green CI, merged by rebase: a ruleset (`.github/rulesets/main.json`, the user's call, 2026-10-31) requires all nine CI checks on a branch up to date with `main`, linear history, and no force push or deletion, with no bypass, the admin included. Releases follow it too: `release` commits on `release/vX.Y.Z`, and `release --tag` tags the merged commit.

### 11.3 Versioning

- **SemVer** `MAJOR.MINOR.PATCH`, starting at `0.1.0`. The git tag `vX.Y.Z` and `set_version()` always match.
- **Before 1.0:**
  - Breaking changes bump MINOR.
  - `feat` bumps MINOR.
  - `fix` and `perf` bump PATCH.
  - git-cliff's `[bump]` settings in `tools/cliff.toml` encode this.
- **From 1.0:**
  - Breaking changes bump MAJOR.
  - In this project "breaking" means incompatible save files, config or mod/content formats, or a changed build interface (`project_n.py` commands, presets).
- Any other commit type bumps PATCH (git-cliff's behaviour), and git-cliff lists it in the changelog under its own group. Releases are cut deliberately with `project_n release`, so a docs-only patch bump only happens if someone asks for it.
- `CHANGELOG.md` is regenerated by `release` and never edited by hand.

### 11.4 Examples

```
docs(design): add 0001 repository and build environment
build(env): pin gcc 15.2 and clang 21.1
build(tools)!: rename `dist` command to `artifact`

BREAKING CHANGE: scripts calling `project_n dist` must use `project_n artifact`.
feat(render): recreate swapchain on window resize
chore(release): v0.2.0
```

---

## 12. CI

GitHub Actions (`.github/workflows/ci.yml`, since phase 4) only runs `project_n` commands, split into parallel jobs (`check` stays the local gate). Every push runs every job (the user's call, 2026-10-31; the public repository's minutes are free): `main`'s ruleset requires all nine on each pull request, and GitHub counts a skipped job as passed, so no required job may be conditional. Pushes to `main` run them again: the rebase merge writes new commits. Dependabot updates the SHA-pinned actions weekly.

| Job | Runner | Runs |
|---|---|---|
| `lint` | ubuntu-26.04 | `selftest` (includes `doctor --docs`), `commit-check --range`, `fmt --check` and `lint --container` over a branch's commits since `main` (on `main` the pushed ones, from `PROJECT_N_COMMIT_RANGE`) |
| `container (<preset>)` | ubuntu-26.04 | `artifact` for `linux-gcc`, `linux-clang` and `windows-msvc` (msvc-wine): clean-container build, tests, dependency check, upload of the archives as `project_n-<version>-<preset>` (plus `-<commit>` unless a tag is built) |
| `releasedbg` | ubuntu-26.04 | `linux-clang`'s `releasedbg` build in its container, the only mode that compiles Tracy's zones (rule 22) |
| `windows (<build>)` | windows-2025-vs2026 | native `windows-msvc` tests, after adding the pinned toolset from `buildtools.vsconfig`: `release`, and `address` (ASan, plus `selftest`) |
| `macos (<build>)` | macos-26 | native `macos-clang` tests: `release`, then `artifact --reuse-build` (that build packaged on a branch, a clean room on `main` and tags), and `address` (ASan) |
| `caches` | ubuntu-26.04 | not a required check: after every job that saves a cache, even failed ones (never on tags), `prune-ci-caches` deletes this ref's superseded cache entries; the only job allowed to (`actions: write`) |
| `release` | ubuntu-26.04 | on a `vX.Y.Z` tag, after every other job passed: `publish` drafts the GitHub release with every preset's game and symbols archives and the changelog section; the user checks the draft and publishes it |

- **Caches**, within the repository's 10 GB (`.github/AGENTS.md`):
  - Setup, saved as soon as its step finishes: the Pixi environments (setup-pixi), the `linux` and `msvc` images in GHCR by content tag (`PROJECT_N_REGISTRY`), the MSVC install for msvc-wine (after `project_n image`), the MSVC 14.50 toolset on Windows, and the macOS XMake bundle.
  - XMake packages, one entry per image or host and toolchain (`lint` and `releasedbg` read `container (linux-clang)`'s, each `address` entry its `release` entry's: no mode or sanitizer picks another package variant), saved by its owner at job end even after a failure.
  - Compiled Clang objects (`PROJECT_N_BUILD_CACHE`: `container (linux-clang)`, `releasedbg`, both `macos` entries; never GCC's or MSVC's) and, in `lint`, which compiles nothing, clang-tidy's results under their own `tidy-` key (each result is keyed on its content, so the cache key hashes no file), warm on branch pushes only (spec 2026-11-13 §2): `main` and tags compile and lint cold, which `project_n` enforces itself (`cold_ref()`); `main` saves its cold build for new branches to start from, and tags save nothing. Before each save `prune-build-cache` keeps only what the run's builds and lint used (XMake's build cache never evicts) and an empty folder is never saved.
  - After every job, the `caches` job keeps each family's newest entry on the ref (`prune-ci-caches`) and deletes the rest.
  - Git LFS objects (`.github/actions/lfs`, in every job but `release`): keyed on the commit's LFS object IDs (`project_n lfs-key`), restored (an older cache on a miss), then `project_n setup` fetches what is missing through Pixi's `git-lfs` (never the runner's, nor `actions/checkout`'s `lfs`); on a miss `project_n lfs-prune` drops unused objects and the cache is saved. LFS downloads, Actions' included, count against the account's 10 GiB a month ([0001.1](0001.1-git-lfs.md) §5).
- **Licence:** no image contains Microsoft's files. They do sit in Actions caches (the MSVC install and the Windows toolset). The repository is public again (2026-10-31), so this relies on `ci.yml` having no `pull_request` trigger: a fork's pull request never runs with this repository's caches. Adding such a trigger needs those caches kept out of it first.
- **Branch protection:** the ruleset in `.github/rulesets/main.json` (§11.2). All nine checks (`release` aside) are required, and every push runs them. Pull requests from forks can't go green (no `pull_request` trigger, see Licence), so only branches pushed to this repository can merge; Dependabot's are.

---

## 13. Risks and spikes

| # | Spike | Pass criteria | Fallback |
|---|---|---|---|
| S4 | **XMake + Pixi toolchains** — ✅ **passed 2026-10-29** (§13.1) | XMake uses the conda-forge GCC and Clang with libc++, not the host's. A C++23 hello-window with one xmake-repo dependency and a doctest test builds, opens a GPU-accelerated window on the host Wayland session, and is debuggable with gdb and lldb from the environment | XMake's `llvm` package toolchain for Clang, plus host GCC with version checks in `doctor` |
| S6 | **Portable Linux artefact** — ✅ **passed 2026-10-29** (§13.2) | The hello-window from `artifact --preset linux-clang` and `--preset linux-gcc` shows no Pixi-environment libraries in `ldd`. Its tests pass in a plain Rocky/Alma 8 container (glibc 2.28) with no Pixi installed | Raise the baseline or bundle the offending library, then document it in `containers/AGENTS.md` |
| S1 | XMake + msvc-wine — ✅ **passed 2026-10-29** (§13.3) | `xmake f -p windows --toolchain=msvc` finds msvc-wine, builds the hello-window and runs its doctest under Wine | Custom toolchain definition in `xmake.lua`, then the §5.6 fallback |
| S5 | Pixi on Windows — ✅ **passed 2026-10-30** in CI (`windows-2025-vs2026`) | The `win-64` environment provides XMake, Python, the Clang tools and git-cliff, and XMake finds the pinned VS toolset | Native XMake install at the pinned version, checked by `doctor` |
| S2 | Bit-identical artefacts — ✅ **passed 2026-10-30** for Linux across machines; Windows after `/Brepro` (§13.2) | Two clean `artifact --preset linux-gcc` runs on different machines match, or the differences are explained (add `-ffile-prefix-map` if needed) | Document "same toolchain" reproducibility rather than "bit-identical" |
| S7 | macOS toolchain (§5.7) — ✅ **passed 2026-10-30** in CI (`macos-26`), with conda's libc++ shipped as a dylib rather than static | On a Mac or CI runner: the `osx-arm64` environment resolves from the same `pixi.toml`, XMake builds the hello-window with conda Clang and static libc++ against the Command Line Tools SDK, the window opens with SDL3 (Cocoa/Metal), doctest passes, and `otool -L` shows only system libraries | Link the system libc++ and raise `MACOSX_DEPLOYMENT_TARGET` until C++23 features are available |
| S3 | Podman on Windows | `artifact --preset linux-gcc` works from PowerShell with podman machine | Document "Windows hosts build Linux artefacts from a WSL shell" |

### 13.1 S4 results

Built on CachyOS (niri Wayland session) with the pins in §3. The spike code is on the `spike/toolchains` branch, which is never merged.

| Check | `pixi-gcc` (GCC 16.2) | `pixi-clang` (Clang + libc++; first 23.1.4, re-verified on 22.1.8) |
|---|---|---|
| C++23 (`<expected>`, `<print>`, ranges) + `fmt` built from source + doctest via `xmake test` | ✓ | ✓ |
| SDL3 3.4.16 window, native Wayland | ✓ OpenGL | ✓ OpenGL and Vulkan |
| SDL3 window, X11 (XWayland) | ✓ | ✓ Vulkan |
| Runtime dependencies of the release binary | libc, libm, libdl, libpthread | libc, libm, libdl, libpthread |
| Highest glibc symbol needed | 2.27 | 2.27 |
| rpath | conda's, removed by `patchelf` | none |
| gdb 18.1: breakpoint, locals, backtrace | ✓, readable containers with the auto-hooked gdbinit (§7.1 rule 8) | ✓ |
| lldb 22.1.8 | ✓ | ✓ with LLVM 22.1.8 (couldn't display libc++ 23 containers, §7.1 rule 9) |

**Findings now encoded in the design:** §7.1 rules 1–11. Most were host leaks or silent fallbacks that would only have surfaced later, as "works on my machine, fails in the container".

**Left for later:**
- SDL picks XWayland by default on niri. Native Wayland needs `SDL_VIDEO_DRIVER=wayland`, or a compositor with the newer protocols SDL prefers. Native Wayland stays the default: proposed with O2 in 0002 §12.1.
- Whether Pixi's build tools can replace XMake's own builds of them (§7.1 rule 5).

### 13.2 S6 and S2 results

The `artifact` flow was run by hand in `project_n-linux` (the spike's `containers/linux.Containerfile`): a clean-room build of both Linux presets, `xmake test`, `patchelf --remove-rpath`, then an `ldd` check that fails on any library in the Pixi environment.

**What the clean container caught,** none of which appeared on the host: the build-machine `ar` leak (§7.1 rule 6), uutils coreutils breaking libtool (§5.2), and `pixi.toml` missing from the package-cache key (§7.1 rule 11). This confirms `check --container` as the merge gate: host builds can't see host leaks.

| Check (both presets) | Result |
|---|---|
| Clean-room build + doctest in `project_n-linux` | ✓ |
| `ldd` after rpath removal | glibc libraries only (libc, libm, libdl, libpthread) |
| Rocky Linux 8, glibc 2.28, no Pixi: `hello`, doctest suite, SDL3 window (offscreen driver) | ✓ all run |
| Container-built window on the CachyOS host, native Wayland | ✓ |
| **S2:** two clean-room rebuilds in fresh containers, same machine and package cache | ✓ all 6 binaries bit-identical |

**S2, full criterion (2026-10-30):** a GitHub runner's container artefacts for `d0e8972` against this machine's for the same sources plus `CHANGELOG.md`, each from empty package caches. Both Linux binaries were bit-identical. The MSVC binary differed in 4 bytes, the link timestamp in the PE header and debug directory; `/Brepro` (cl and link) makes it deterministic, and two clean local builds at different times now match. A cross-machine re-check of the Windows artefact waits for CI.

### 13.3 S1 results

Built in `project_n-msvc` (the spike's `containers/msvc.Containerfile`) from the same `xmake.lua` as Linux.

| Check | Result |
|---|---|
| XMake detects msvc-wine `cl.exe` as "Microsoft C/C++ Compiler (x64)" | ✓ |
| doctest, `fmt` and SDL3 built from source with MSVC (CMake + Ninja under Wine) | ✓ |
| C++23 hello + `fmt`, doctest suite, SDL3 window built (`/std:c++23preview`) | ✓ |
| `xmake test` runs the Windows test binary under Wine with no extra setup | ✓ |
| `hello.exe`, `hello_test.exe`, `window.exe` (offscreen driver) run under Wine | ✓ |
| Imports, default `/MD` | Windows system DLLs plus the MSVC runtime (`MSVCP140`, `VCRUNTIME140`, UCRT) |
| Imports with `set_runtimes("MT")` (O4) | `hello.exe`: `KERNEL32.dll` only. `window.exe`: Windows system DLLs only. Packages were rebuilt with `/MT` automatically, and tests and window still pass |

**Found and fixed:** the half-written Wine prefix (§5.3) and MSVC's ignored `/std:c++23` (§7.1 rule 12).

**Image size (phase 2):** `project_n-linux` is 10.1 GB, and `project_n-msvc` adds 1.8 GB. Most of the base is probably Pixi's package cache left next to the installed environment, so clear it after `pixi install`. What looked like a second toolset (14.51) is an empty servicing stub (`Auxiliary/*.props`, 8 KB), but XMake's msvc-wine detection takes the newest folder under `VC/Tools/MSVC` as the toolset (`--vs_toolset` is Windows-only), so its include and library paths named 14.51; compiles only used 14.50 because msvc-wine's wrappers set their own. `ensure_msvc` removes toolset folders without `bin/`. The side-by-side 14.50 component is Microsoft's pin; patch levels inside it (ASan 14.50.35734, SDK 10.0.26100.18) follow Microsoft's current manifest at install time, so `manifest.json` records what msvc-wine used.

**Cosmetic (phase 2):** Pixi in the container warns that it found the host's `/src/.pixi/envs` through the bind mount and ignores it. The host environment isn't modified.

---

## 14. Open questions

None open here. Deferred to the architecture doc: O2 (its answer proposed in 0002 §12.1, A19) and O6 (carried in 0002 §15, where its text and default now live). O5 is answered: Git LFS ([0001.1](0001.1-git-lfs.md), D14).

---

## 15. Implementation phases (after go-ahead)

Each phase lists the host tools from §5.0 that must be installed before it starts.

0. **Commit this design doc** as `docs(design): add 0001 repository and build environment`. Commits follow §11 by hand until phase 2. *Install first: Git.*
1. ✅ **Spikes** (Linux part done 2026-10-29: S4, S6, S1 passed; S2 partial) in a scratch branch that is never merged: S4 → S6 → S1 → S2, then S5 → S3. Fix the exact versions.
   - *Install first, on Linux:* Pixi (S4), Podman (S6, S1, S2).
   - *Install first, on Windows:* Pixi, Podman and VS Build Tools (S5, S3).
   - S5 and S3 need a Windows machine. They don't block the Linux work in phases 2 and 3 and can run whenever one is available.
2. ✅ **Skeleton** (no new installs; done 2026-10-29 on `setup/repository`. `check --sanitizers`, `check --container` and all three `artifact` builds pass):
   - `pixi.toml` and `pixi.lock`
   - `tools/project_n.py` with `commit-check` first, plus `.githooks/commit-msg` and the tests
   - `xmake.lua` (`set_version("0.1.0")`) with a hello-window target and one doctest test
   - lint/format configs and `cliff.toml`
   - both containers and the `.vsconfig`
   - all AGENTS.md and CLAUDE.md files
   - the `git-commit` and `agent-docs` skills
3. **Workflow green:**
   - ✅ A native build, run and debug works from the editor on this machine (Wayland by default since `defcefe`).
   - ✅ `check` and `check --container` pass.
   - ✅ `artifact` produces Linux and Windows builds.
   - ✅ The native Windows build runs (CI `windows` job, 2026-10-30).
   - ✅ The first `release --dry-run` succeeds (2026-10-30, would release v0.1.0).
   - ✅ Then create the `release`, `bump-toolchain` and `add-dependency` skills. Licences are recorded as comments on each `add_requires` line.
4. ✅ **CI and macOS** (2026-10-30): GitHub repository, workflows and caches (§12), branch protection, `doctor --docs`, the `macos-clang` preset (§5.7). Backlog skills follow as their triggers fire.

---

## Appendix A: alternatives considered

| Option | Why not (for now) |
|---|---|
| uv only | Can't provide C++ toolchains. Pixi uses uv internally for PyPI packages |
| Host compilers + apt toolchains in containers | Two sources of compilers drift apart |
| mise / asdf | No prebuilt GCC; toolchains would be assembled from scattered release tarballs |
| Nix / Guix | No Windows support |
| Steam Runtime SDK as the Linux artefact base | Dropped. It's a second environment alongside Pixi, and shipping on Steam isn't a requirement. Revisit if a Steam release needs it, since Steam runs plain glibc-baseline binaries anyway |
| Dev Containers / distrobox for daily work | Development stays on the host |
| Docker | Not rejected for function. Podman is preferred because it's daemonless and rootless |
| CMake | XMake was a stated choice |
| clang-cl + xwin instead of msvc-wine | It isn't MSVC. Possible later preset |
| Windows containers | See §5.6 |
| C++ modules | Out of scope by decision |
| Catch2 / GoogleTest | doctest chosen for compile speed |
| commitlint / commitizen / cocogitto | An extra dependency for a ~30-line check. git-cliff covers changelog and versioning |
| Merge commits / squash merges | Linear rebase history chosen. Every commit stays validated and visible to git-cliff |

---

## Appendix B: resolved questions (2026-10-29)

| # | Question | Answer |
|---|---|---|
| Q1 | Base image | Ubuntu LTS for all images |
| Q2 | Clang standard library | libc++ |
| Q3 | Test framework | doctest |
| Q4 | Hosting / CI | GitHub eventually; workflows deferred |
| Q5 | Linux baseline | Steam Runtime SDK at first, later dropped in favour of the Pixi/conda-forge sysroot (see O1) |
| Q6 | Editor config | Nothing committed at first; since 2026-11-01, VS Code settings that pin clangd (§4 notes) |
| Q7 | Accept conda-forge compiler lag | Yes |
| Q8 | Entry point name | `project_n` |
| Q9 | Changelog / versioning | git-cliff, SemVer |
| Q10 | Merge strategy | Linear history, rebase only |
| O4 | Windows C++ runtime | Static (`/MT`), matching Linux |
| O1 | Linux glibc baseline | 2.28 (conda-forge `sysroot_linux-64` 2.28) |
| O2 | Bundled vs system Linux libraries | Proposed in 0002 §12.1 (A19) |
| O3 | VS Build Tools licence fits the project | Yes |
