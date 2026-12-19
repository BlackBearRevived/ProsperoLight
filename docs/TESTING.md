# Testing ProsperoLight

Run host checks from WSL:

```sh
make test
make lint
make app
```

`make test` runs the host unit and integration suites, performance guards and
the updater tests. Regression cases include reloading saved settings after a
failed write, a library timeout on a reachable PC, and a short press and release
within one poll on both primary and secondary controllers.

Run `make test-self-update` to exercise the updater engine and its helper with
AddressSanitizer and UndefinedBehaviorSanitizer. The GitHub Actions Build job
also runs this target before packaging. Use `make launcher-check` for launcher
scenarios, including topic navigation, conditional controls, reset confirmation,
language selection, library refresh and host app-switch confirmation.
Run `make launcher-layout-check` to audit the launcher in every supported language.
These checks run on a Linux or WSL host without a console or Sunshine server.

CI restores the compiler cache, downloaded dependencies, and the built stream
archives and Lapy helper. Tests and package verification run on each build.
The **Report compiler cache statistics** step shows that run’s hits and misses.

`make lint` checks formatting, static analysis, shell syntax, PS5 metadata,
assets, and accidental local-path leaks. `make check` is the combined host
gate.

Hardware validation is intentionally separate. Use the sequence in
[VALIDATION.md](VALIDATION.md), acquire the shared PS5 lock only for a console
test, and release it immediately when the test ends. Never change console
settings as part of the test process.
