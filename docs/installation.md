# Existing session upgrade and recovery

Detected previous installation on this machine:

- `/usr/local/libexec/rustwood-wm` (ELF binary).
- `/usr/local/bin/rustwood-session` (standalone launcher).
- `/usr/share/wayland-sessions/rustwood-wm.desktop` (Name=Rustwood WM).
- `~/.config/rustwood-wm/config.toml`.
- `/usr/local/share/rustwood-wm/session-files.json` (ownership hashes).

The desktop Exec/TryExec both refer to the existing launcher. The checked upgrade
keeps these paths and adds `/usr/local/bin/rustwoodctl`; it does not create another
session entry. Niri, GNOME and SDDM configuration are outside the file set.

`python3 scripts/upgrade-floating.py prepare` verifies those paths and refuses
ambiguous/duplicate sessions and symlinks. It saves before/after bytes, hashes,
a migrated TOML candidate, dependency checks, plan.json and rollback.sh in a
private local/redesign/upgrade-TIMESTAMP directory. Config migration preserves
nonobsolete settings and custom actions, removes the old viewport table/actions,
adds the new default bindings without overwriting custom keys and disables
animations. The new binary validates the result before any live config is changed.

Apply requires a complete source-matching receipt from validate-floating.py and
unchanged original target hashes. Files are atomically replaced individually;
an exception restores already changed files. The operation saves actual ownership
at execution time, preserves the user config owner and installs system files as
root. The running session is not restarted. No operation sends a message to SDDM.

```sh
python3 scripts/validate-floating.py
python3 scripts/upgrade-floating.py prepare
sudo python3 scripts/upgrade-floating.py apply /absolute/upgrade-directory
sudo /absolute/upgrade-directory/rollback.sh
```

Rollback is executable and checks that target bytes still match the staged new
version. It restores the saved binary, launcher, config, desktop, manifest and
removes a newly introduced rustwoodctl. If an administrator has modified these
files after the upgrade, inspect that change before rolling back; the script
refuses to overwrite it.

In the agent sandbox the system paths are read-only. The prepared candidate is
reviewable, but system replacement requires the final sudo invocation from an
ordinary terminal after full validation. Until then the previous release stays
installed. A preparation is not an installation or a tested rollback on disk.
