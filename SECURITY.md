# Security policy

## Supported versions

Security fixes go into the latest release only. If you are on an older version, update from
[the releases page](https://github.com/hellquist413/SKIFT/releases/latest) before reporting.

## Reporting a vulnerability

Please do not open a public issue for a security problem.

Report it privately through
[GitHub's private vulnerability reporting](https://github.com/hellquist413/SKIFT/security/advisories/new),
or by email to [skift@hellquist.org](mailto:skift@hellquist.org).

Include what you can of:

- the SKIFT version, the format (VST3, AU, CLAP or standalone), your host and your OS
- what an attacker can do, and what they need first (a crafted file, a network position)
- the steps or the file that reproduce it

You will get a reply within a week. SKIFT is maintained by one person, so a fix can take longer
than that; you will hear how it is going, and you will be credited in the release notes unless you
would rather not be.

## Scope

In scope: the plugin and the standalone app, the files they load (`.synthpreset` presets,
`.fxpattern` patterns, user samples), the update check against the GitHub API, and the release
binaries and installers.

Out of scope: bugs in a host or in JUCE itself (report those upstream), and problems that need an
attacker who can already write to your plugin folders.
