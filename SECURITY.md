# Security policy

## Report a vulnerability privately

If faceid unlocks for the wrong person, accepts a stale result across suspend, exposes enrollment data or grants an unauthorized caller access, send a private report. On the project's GitHub repository, open **Security and quality → Advisories → Report a vulnerability**. If the button is unavailable, open a public issue asking only for a private reporting channel. Keep the details for that channel. [GitHub's private reporting instructions](https://docs.github.com/en/code-security/how-tos/report-and-fix-vulnerabilities/report-privately)

Include the affected commit or package revision, distro and desktop versions, service involved, expected behavior, what you observed and the impact. Share only the relevant redacted messages. Omit face images, embeddings, enrollment templates, keys, participant-level data and identifying details such as usernames, home paths, hostnames and device serial numbers, even in a private report.

## Experimental threat model

faceid targets a person with physical access to a laptop who tries to unlock it using their own face, a printed photo or a display showing a photo or video. Every match requires infrared evidence. The reference camera rejected one phone presentation. Resistance to prints and replay and the false-accept rate still need measurement. Identical twins, 3D masks and an attacker with root access are outside the current threat model. [Project plan](docs/PLAN.md#4-threat-model--security-principles) · [Prototype results](docs/phase1-results.md)

The daemon owns capture, matching and access to encrypted templates. PAM asks the daemon over a local socket. The package ships with PAM face authentication disabled. During an opt-in rollout, keep password access available and verify it on the target service with the camera covered. The KDE lock screen has a separate Password option. For deployment limits, outstanding tests and recovery steps, see the [rollout guide](docs/integration/README.md), [KDE guide](docs/integration/kde-lockscreen.md) and [current status](docs/status.md).
