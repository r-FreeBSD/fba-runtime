# Host firewall policy validation — FBA 0.4.1

> The previously open install/staging findings were fixed in 0.4.3. See
> [INSTALL-VALIDATION.md](INSTALL-VALIDATION.md) for the follow-up qualification.

Target: disposable FreeBSD 15.1-RELEASE amd64 VM, AppJail 5.11.0,
Clang 19.1.7, Python 3.12. Tests were run natively on 2026-12-30.
This is development qualification, not production sandbox certification.

## Confirmed defect and correction

The Unix engineer review reproduced a host-policy bypass in runtime 0.4.0:
a host TCP egress deny blocked a host probe, but an FBA probe connected because
FBA's ingress pass created a floating PF state. Unchanged root rule bytes did
not prove unchanged policy. Earlier ACCESS/BACKEND validation claims about
firewall preservation are superseded by this record.

The corrected child filter has match tags and quick blocks, with **no pass or
keep-state rules**. Host rules alone authorize traffic and create states.
The non-quick root hook, default deny and interface-bound host passes are checked
before launch, including nested active rules. Identity-based and translation-pass
policies, skipped FBA interfaces, unreadable/oversized policy output and existing
reserved-address states fail closed. Nothing rewrites host policy to satisfy
these prerequisites. See [NETWORK.md](NETWORK.md) for provisioning and recovery.

The independent Unix engineer source review caught two additional validator
edge cases: a table named `<if-bound>` inside state options and an unrelated
`110.253.0.2` state. Exact option and address-boundary tests cover both fixes.
Review also led to best-effort attempts of all scoped state-cleanup forms and
IPv4 resolver selection in the fixture. Native cleanup assertions also found
that removing rules alone retained the private table; cleanup now explicitly
flushes tables only within the owned child anchor.

## Regression coverage

The explicitly marked disposable policy fixture exercises:

| Host policy | Host probe | FBA probe |
| --- | --- | --- |
| Qualified allow | TCP and UDP DNS replies succeed | Both succeed |
| Egress TCP deny | TCP denied, DNS succeeds | Same |
| Nested-anchor egress TCP deny | TCP denied, DNS succeeds | Same |
| Egress UDP DNS deny | TCP succeeds, DNS denied | Same |
| Ingress TCP deny after FBA hook, from guest address | Both succeed | TCP denied, DNS succeeds |
| Default deny without passes | Both denied | Both denied |

Legacy quick hooks, floating passes (including nested passes), skipped owned
interfaces and pre-existing guest-address states must refuse launch. The seeded
state survives refusal unchanged. Normal exit leaves no guest original/reply/
pre-NAT states, child filter/NAT rules or private table. Unrelated SSH state IDs,
root/other-anchor rules, canary table, interfaces, forwarding, devfs rulesets and
`/etc/pf.conf` are compared before and after. Only the owned empty FBA anchor body
is normalized when comparing recursive output.

The separate existing internet regression covers public TCP/DNS, denied host,
private, metadata and IPv6 targets, occupied-rule/table preservation, and SIGTERM
cleanup. Runtime, authorization, update/rollback, SDK and file-broker tests are
run with the same native backend; strict C compilation and Clang analysis check
the changed helper. Exact results and artifact identities are recorded in
[evidence/firewall-validation.json](evidence/firewall-validation.json).

## Limits

This contract deliberately refuses old quick-hook/floating-state provisioning.
An administrator may need reviewed policy changes before internet apps can run;
FBA itself does not migrate the policy. It is not arbitrary PF/IPFW compatibility.
The reserved subnet/address must remain exclusive, and administrators must retain
the integration contract on later reloads. Normal PF state lifetime semantics
still apply; a host rule reload does not automatically revoke established states.

Physical GPU/camera/audio, additional BSDs/PF versions, hostile production load
and independent production security certification are outside this change.
The two separate review findings about repeated Makefile installation/staging
remain open; the fresh package-staging path was used for this build. Artifacts
are unsigned local development builds; nothing was pushed or published.
