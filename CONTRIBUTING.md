# Contributing

Contributions are welcome: bug reports with logs, fixes, renderer and performance work, documentation.

## Before you start

- Read [docs/building.md](docs/building.md) for the build, and [docs/progress.md](docs/progress.md) for where things
  stand and why.
- Never commit anything made from the game: the generated code (`generated/`), shaders, dumps, captures, logs with
  game data, or the game's files. `.gitignore` keeps the usual places out; check `git status` before you commit.
- Test on a real console at stock clocks when the change can affect speed or the picture, and say what you tested.

## Licensing of contributions

FH1-nx is licensed under the GNU GPL v3 with the additional terms in [NOTICE.md](NOTICE.md). By contributing you agree
that your contribution is licensed under the same terms ("inbound = outbound"), and you keep the copyright of your
work.

Every commit must be signed off, certifying the [Developer Certificate of Origin 1.1](https://developercertificate.org):
that you wrote the change, or have the right to submit it under the project's license. Add the line with
`git commit -s`:

```
Signed-off-by: Your Name <you@example.com>
```

A GitHub noreply address is fine. The sign-off is what lets the project show who wrote what, which matters when the
license has to be enforced (see [docs/takedowns.md](docs/takedowns.md)).

## Forks

Forks are welcome. If you distribute builds of a fork, give it its own name ([TRADEMARK.md](TRADEMARK.md)), mark it as
modified, keep the notices, ship the license and offer the source ([NOTICE.md](NOTICE.md)). Never ship the game's
files with it.
