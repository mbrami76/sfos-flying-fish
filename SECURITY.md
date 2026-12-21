# Security

Problems are reported privately through the private vulnerability reporting of the repository: the "Report a vulnerability" button on the [Security tab](https://github.com/mbrami76/sfos-flying-fish/security/advisories/new). Nothing about an open problem belongs in a public issue.

## Design

- All connections are encrypted; there is no unencrypted fallback.
- Every connection needs a password shown on the phone.
- The server runs only after it is started on the phone.
- The network-facing program has no device rights; the privileged program has no network socket.

## The certificate warning

The phone makes its own certificate at the first start and keeps it. No authority vouches for it, so the browser warns at the first visit, and again when the address of the phone changes.

| Browser | The warning says | To accept, after comparing |
|---|---|---|
| Chromium | `Your connection is not private`, `NET::ERR_CERT_AUTHORITY_INVALID` | "Advanced", then "Proceed to (address) (unsafe)" |
| Edge | the same warning and code, in the language of the system | the same two steps |
| LibreWolf | a security warning, `MOZILLA_PKIX_ERROR_SELF_SIGNED_CERT` | the button to proceed to the address, marked as risky |

The warning itself shows no fingerprint. Compare before accepting: open the certificate in the browser's viewer and read its SHA-256 fingerprint. It must be the one shown on the phone: the complete one below the Stop button, or the short one, which is its first and last four bytes. A certificate made to match the short one needs about 2^64 attempts.

A computer on the same network can:

- see that a connection exists, between which addresses, when and how much is sent;
- answer in place of the phone with a certificate of its own. The browser then warns, and the fingerprint differs. If that certificate is accepted all the same, the other computer receives the password and everything typed, and can use the password on the phone;
- send wrong passwords, which count against the same limit as all others and can stop the server, or hold connections open.

It cannot read the password, the picture or the input of a connection whose fingerprint was checked.

The password is not sent in clear text on any network path: the port speaks TLS only (1.2 or 1.3), the page is loaded over it, the page sends the password only over `wss://`, and there is no unencrypted port or redirect. Inside the phone it passes between the parts over a local socket and the system bus.

## Passwords

A new one at every start: 9 characters out of 31, kept in memory only. Three wrong attempts are free, then the wait is 1, 2, 4, 8, 16, 32 and then 60 s; after 30 in a row the server stops.

## Rights

| Part | Has | Has not |
|---|---|---|
| network part | the network; its own certificate | screen, input, clipboard, user files, any extra group |
| privileged part | screen capture, input injection, clipboard | any network socket, root, any capability |
| application | start and stop, reading the password and the state | the rights of the other two |

No part runs as root.

The "no screen" column above is enforced for the network part by keeping `/run/display` and
`/run/user` out of its own view of the filesystem (it cannot open the compositor socket at all).
On the device image this project has been tested against, that compositor socket itself is
reachable by any local account, not only the "privileged" one: an account with no rights of its
own, logged in locally, could already draw over the screen before this project existed, and
without the network part being involved. This project did not set that permission and cannot
change it; keeping the network part away from the socket closes its own part of that exposure,
not the exposure itself. Binding the recorder and reading a frame stayed refused to such an
account in every test; no protocol that would let it inject input was found either.

## Out of scope

Unsandboxed malicious software running on the phone as the normal phone account is not defended against. Such software can start the server, obtain the password and relay it.
