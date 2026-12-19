# Contributing to Composia

## Investigate first

Read the [engineering principles](docs/engineering-principles.md). Trace the behavior
through the implementation, [architecture](docs/architecture.md), relevant guides,
tests and Git history. Identify which layer owns the change.

For a bug, record the revision, expected result and actual behavior. Reproduce the
problem where practical and establish the root cause. Write a focused regression
test and verify it fails for the original reason. Implement the smallest fix that
addresses that cause. For a new API, show the calling code and explain where the
existing API falls short.

## Build and test

Follow the [Windows requirements](README.md#requirements) and
[Release build instructions](README.md#building) to run the core suite. For a
focused rerun, list matching scenarios first in an x64 Visual Studio developer shell.

```powershell
ctest --preset release -N -R '^element-'
ctest --preset release -L core -R '^element-routing$' --no-tests=error
```

| If you change | Also check |
| --- | --- |
| Public headers or CMake | Run `layers` and the package and subproject consumers in Debug and Release. Check the [compatibility policy](docs/releases.md). |
| Lifetime or callbacks | Exercise reentry and teardown with [AddressSanitizer and stress tests](docs/testing.md#running-the-tests). Check [memory growth](benchmarks/README.md#window-lifetime-and-input) over repeated use. |
| Drawing, layout or input | Run relevant [pixel and interaction tests](docs/testing.md#what-the-tests-check) on hardware and WARP where available. Check first paint, resize and DPI changes. |
| Controls | Test keyboard navigation, focus, cancellation and [accessibility](docs/testing.md#screen-reader-and-inspection-tests). |
| Performance | Include the [workload](benchmarks/README.md), build, machine and before/after measurements. |
| Website or documentation used by the site | Check the [website build and links](website/README.md#validate-and-deploy). |

Run [desktop tests in isolation](docs/testing.md#running-the-tests). Wait for
observable state before sending input. Verify the original case after the fix
and check for regressions in behavior, architecture and performance.

## Review and commit

1. Keep contracts in the public headers and implementation details in the source
   tree. Update the relevant [guide](docs/guide.md) or example. Record public API
   changes and migration steps in the [changelog](CHANGELOG.md).
2. Describe the user-visible result and tradeoffs. Report what passed, failed,
   was skipped or remains unverified. Include a reproducer or measurements where
   relevant.
3. **Before committing, obtain independent review from a GPT-6.3 Astra agent.**
   Have the reviewer check the final diff against the original case and test
   evidence. Investigate findings, verify corrections and have the reviewer
   recheck any changes.
4. Make each commit atomic and buildable. Include the tests for that behavior
   and separate unrelated cleanup. Follow the repository's conventions and use
   a short imperative subject.
