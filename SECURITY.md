# Security

Report vulnerabilities privately through
[GitHub security advisories](https://github.com/Trick230/sill/security/advisories/new). Please do not
open a public issue.

Only the latest commit on `main` is supported until the first release.

Web content is handled by the WebView2 runtime in its own sandboxed processes, and Microsoft updates
it. Problems in the engine itself should go to Microsoft. Sill's own surface is the session file, the
command line, addresses and titles coming from pages, and messages from other processes.
