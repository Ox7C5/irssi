# Configuration fragments

When the personal `config` file is missing, Irssi reads regular files with
numeric prefixes from the sibling `config.d/` directory. It joins them in
ascending numeric order, breaking ties by filename, and passes the result to
the existing configuration parser. With no matching files, Irssi uses its
existing defaults.

The fallback applies on startup and reload. Saving still writes a single
`config` file; set `settings_autosave = "no";` in the `settings.core` block
to prevent autosave from creating a file that takes precedence over the
fragments.

The build and all six Meson test suites passed. The new regression test covers
numeric ordering, joining fragments, single-file precedence, and preserving
the active configuration after a failed reload.
