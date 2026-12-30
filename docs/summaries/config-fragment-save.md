# Configuration fragment write-back

Irssi remembers whether the active configuration came from `config.d`.
Plain `/SAVE` and autosave now update the fragments, while `/SAVE <path>`
still exports a complete configuration to one file.

The parser records source spans. Updates replace the effective definition
in place, and deletions remove all definitions of the item so an older
definition cannot reappear. New entries go into the last definition of
the containing section; new sections go into a local fragment
that sorts after the other inputs. Blocks and lists can still span files.

Irssi compares the sources with its loaded snapshot and verifies the
proposed configuration before replacing any files. If the sources change
externally, `/SAVE` refuses to overwrite them and autosave uses
`config.autosave`. Regression tests cover split blocks, duplicate keys,
aliases, list edits, repeat saves, export, and write conflicts.
