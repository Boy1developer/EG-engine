# Contributing

Thanks for your interest in EG Engine. The project is an early prototype, so design discussions are useful before larger changes.

## Before you start: open an issue first

Every change starts with an issue, no exceptions:

- Open an issue on GitHub and describe what you want to add or change, and why.
- We discuss it there and decide together whether the work should start, and in which direction.
- Only after that decision should you write code.

A pull request that arrives without this preparation is rejected automatically: it is closed without review, however good the code looks. If you are not sure whether something needs an issue, open one anyway - a small question costs less than a rejected pull request.

## Guidelines

- Keep pull requests focused and describe the user-visible change.
- Do not commit build output, generated dependencies, or local IDE files.

## Code changes

- Use C++20 and follow the existing naming and formatting style.
- Keep engine data types independent from editor widgets where practical.
- Update the README when project capabilities or build instructions change.

## Building

See [Build instructions](README.md#build-instructions). The editor builds on Windows (Direct3D 11/12) and Linux (Vulkan); the Linux manual checks are listed in [docs/linux-manual-test.md](docs/linux-manual-test.md).
