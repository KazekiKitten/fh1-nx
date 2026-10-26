# Pinyon Shift's host code (vendored)

From Pinyon Shift (`~/Port/pinyon-shift`, commit `9331e453`, BSD 3-Clause, see LICENSE): `src/` and `include/` as
they were, so FH1-nx can patch them for the Switch without touching that checkout. The generated code (../../generated)
calls about 200 of these hooks directly. FH1-nx's changes are marked `FH1-nx:`; `git diff --no-index
~/Port/pinyon-shift/src src` lists them.
