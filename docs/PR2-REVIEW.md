# PR 2 static-analysis review

The hosted CodeQL results check reported ten findings on the initial PR head.
The counter-writing examples now use `open` with `0600`, `O_NOFOLLOW` and
`O_CLOEXEC`, restrict existing counter descriptors with `fchmod`, and close the
descriptor if `fdopen` fails. These address alerts 14 and 16 without relying
on the caller's umask.

The remaining instances were checked against their complete call paths:

| Alerts | Disposition and evidence |
| --- | --- |
| 11, 12, 13: deployment paths | False positives. `valid_id` forbids path separators; `read_selection` opens a root-owned regular file with `O_NOFOLLOW`, validates the bounded fields and applies `valid_deployment` to both tokens. A deployment is exactly `root` or `revision-` plus six alphanumeric characters. These values cannot traverse directories. |
| 7: desktop link replacement | False positive. The links reside in the root-owned deployment image; apps cannot rename its entries. Runtime operations hold the database lock, and the helper refuses a non-root-owned/non-symlink existing link. A caller-owned session socket is deliberately exposed only through the installed app's grants. |
| 8: installation staging | False positive. `mkdtemp` creates a private directory beneath the validated root-owned runtime database. Only the privileged runtime can rename that entry; the database operation lock excludes concurrent runtime changes. |
| 9: state directory | False positive. The state directory's parent is root-owned and not group/world writable, checked by `ensure_directory`. Giving the app ownership of the leaf does not grant rename/replacement rights in its parent. |
| 10: account information | False positive. The session-policy record exposes only the authenticated caller's numeric UID and installed manifest permissions. It never outputs a password field or other secret from `getpwnam`; the GUI validates that UID against its own identity. |
| 15: media fixture | Fixed in the test. It now attempts owner-only `0600` permissions and still requires `EPERM`. The ownership-denial assertion remains enabled, without requesting a world-writable node. |

These are instance-specific dispositions, not disabled queries or a relaxed CI
policy. They do not establish production sandbox security. The separate native
lifecycle, permission, recovery and host-policy tests remain enabled.

The appearance review is addressed in the Hello World README: its dark/blue
appearance follows the requested desktop sample design. Its isolated image does
not expose host font directories; host theme/system-font synchronization is a
documented limitation rather than an asserted native-desktop capability.

## Independent Unix engineering review

A separate Unix engineer traced alerts 7–13 independently and found no runtime
defect under the enforced root-owned-parent-directory trust boundary. The
review confirmed that selection contents are not used before no-follow open,
regular-file/owner/mode/length checks and strict token validation; app ownership
of a state leaf cannot grant replacement rights in its protected parent. The
session-policy output contains public identity and permission metadata, never
password data. Baseline alert 5 was not assessed for a global disposition.

The review added ID/deployment traversal assertions to `tests/policy.c` and a
native `tests/selection.c` regression, run by the privileged FreeBSD CI suite.
The latter checks valid/default records, unsafe modes, non-root ownership,
missing/duplicate/extra fields, traversal, embedded NULs, oversized records,
FIFOs and symlinks. No runtime guard, query, security check or firewall policy
was removed or relaxed. Native results must pass on the final PR revision.
