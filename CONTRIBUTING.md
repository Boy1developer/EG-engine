# Contributing

Thanks for your interest in EG Engine. The project is an early prototype, so design discussions are useful before larger changes.

## Before you start

- For a new feature or a large refactor, open an issue first to discuss the design.
- Keep pull requests focused and describe the user-visible change.
- Do not commit build output, generated dependencies, or local IDE files.

## Code changes

- Use C++20 and follow the existing naming and formatting style.
- Keep engine data types independent from editor widgets where practical.
- Update the README when project capabilities or build instructions change.

## Building

See [Build from Source](README.md#build-from-source). The repository currently builds the scene foundation and editor panel libraries; the standalone application and renderer are still in development.
