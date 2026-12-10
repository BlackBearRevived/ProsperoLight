# Notes for coding agents

- Build, test and lint: docs/GETTING_STARTED.md, docs/TESTING.md (`make test`,
  `make lint`, `make app`). Contribution rules: CONTRIBUTING.md.
- Third-party code is never committed: it is pinned in `deps.json` and fetched by
  `tools/deps.py`; changes to it are patches in `patches/<name>/`
  (docs/DEPENDENCIES.md).
- Releasing a new version (which files to edit, checks, tagging):
  docs/RELEASING.md.
