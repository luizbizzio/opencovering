# Security policy

## What counts as a security issue

A security issue is a fault in this software that could harm someone who runs it. Examples:

- a crafted starting file, checkpoint or option that makes the program execute code, or read or write memory out of bounds;
- a run that writes, replaces or deletes files outside the folder that it was given;
- a crafted covering file that makes one of the Python verifiers execute code or write files.

These are **not** security issues. Please report them as a public
[issue](https://github.com/luizbizzio/opencovering/issues):

- a wrong result, such as a covering that misses a t-subset, or a verifier that accepts one;
- a crash or an error message without a harmful effect;
- high use of the processor. This is expected and is not a security issue: `search` uses one worker by default, and `--threads` sets
  more; `bench` uses all hardware threads.

## Reporting a vulnerability privately

Do not open a public issue for a vulnerability. Use GitHub's private vulnerability reporting:

1. Open the **Security** tab of the repository.
2. Choose **Report a vulnerability**, or go directly to
   <https://github.com/luizbizzio/opencovering/security/advisories/new>.

Please include:

- the version or commit, and the operating system;
- the exact command and the input files;
- what happens, and what harm it could do.

You can expect a first answer within 7 days. Reporters are credited in the release notes, unless they ask otherwise.

## Supported versions

| Version | Supported |
|---|---|
| latest release | yes |
| older releases | no, please upgrade |

## Downloads

Download compiled programs only from the
[releases of this repository](https://github.com/luizbizzio/opencovering/releases), and compare their SHA-256 with the value given
there.
