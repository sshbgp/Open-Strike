# Security policy

## Reporting a vulnerability

Please report vulnerabilities privately through GitHub's
**Security > Report a vulnerability** (private vulnerability reporting) on this
repository. Do not open public issues containing exploit details, secrets or
personal information.

Include the affected component (client, server, editor, file loader), steps to
reproduce and the impact. We aim to acknowledge reports within a week.

## In scope

- The dedicated server and network protocol (crashes, memory corruption, cheating
  through malformed packets, denial of service from a single client).
- File loaders: `.wmap`, `.bsp`, glTF, images and configs (malformed-file crashes).
- Anything that executes commands or opens files based on untrusted input.

## Never commit

- API keys, tokens, passwords or private keys; `.env` files.
- Personal filesystem paths or account identifiers.
- Logs containing connection or player data.

If a secret is committed, revoke it immediately, then remove it from history.
