# Contributing

Open an issue before a large change, so the design can be agreed first.

1. Run `tools\setup.ps1` once and `tools\build.ps1` to build.
2. Keep to the layers in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md). Logic that needs no Windows or
   WebView2 belongs in `src/core`, with a unit test.
3. Format with the repository's `.clang-format`. New warnings are not accepted.
4. Fix bugs with a test that fails first.
5. Before opening a pull request, run the unit tests and `tests\e2e\hidden.ps1 tests\e2e\run.ps1`.

A feature must state what it costs while idle. Sill declines features that run a timer, hold memory or
start a process when they are not in use.

New dependencies need a strong reason and must be pinned by hash in `tools\setup.ps1`.
