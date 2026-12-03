# Stock bash 5.3 build notes

Static ARM bash deployed as `/Customer/sshd/bash.bin`, copied to `/tmp/b`
by `/Customer/sshd/start.sh` each boot (tmpfs). Dropped into dropbear via
patched string `exec /tmp/b  -i` at dropbear offset 125637.

## Local build tree (not in repo — rebuild from bash-5.3 + readline-8.3
## + ncurses-6.5 sources):

    arm-linux-gnueabihf-gcc -O2 -static ... (see /tmp/armbash build logs)

## REQUIRED PATCH — jobs.c initialize_job_control()

Without it every SSH login prints:

    b: cannot set terminal process group (NNNN): Inappropriate ioctl for device
    b: no job control in this shell

Patch (applied in the build tree, ~line 4745):

    -  if (interactive == 0 && force == 0)
    +  /* chiqtvhack: quiet path when stderr is not a tty (pipe-mode) */
    +  if ((interactive == 0 && force == 0) || isatty (fileno (stderr)) == 0)

Effect: interactive bash on pipes takes the non-job-control path
silently instead of attempting tcsetpgrp/tcgetpgrp on a pipe and
printing both warnings. Job control was already non-functional (no
ctty, no devpts) — behaviour unchanged, only the noise is gone.

## Files

- `analysis/ssh/sshd/bashrc` -> `/Customer/sshd/root/.bashrc`
  (bind-mounted to `/root/.bashrc`; HOME=/root)
  Debian-flavoured: LS_COLORS (dircolors default db), coloured PS1
  `root@tv:~#`, history 2000 + HISTTIMEFORMAT, Debian aliases
  (ll/la/l, grep --color=auto), LESS=-R, EDITOR=vi, TERM=xterm
  fallback (dropbear pipe-mode sends no TERM — needed for readline
  arrow keys / line editing).
- PS1 hardcodes `root@tv` because `\u` resolves to "I have no name!"
  under the bind-mounted /etc/passwd.
