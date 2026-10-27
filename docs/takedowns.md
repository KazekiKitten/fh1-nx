# Repacks and takedowns

FH1-nx is free software and forks are welcome. What its authors act against are repacks that bundle FH1-nx with the
game's files, usually as an NSP or a "ready to play" download. This page explains what can be done about them and how.

> This page is practical guidance, not legal advice. Laws differ by country. For a lawsuit, talk to a lawyer.

## Why most repacks can be taken down

A repack copies FH1-nx's code (the NRO is a compiled copy of it). The GNU GPL v3 allows that only on its conditions
([NOTICE.md](../NOTICE.md), [LICENSE](../LICENSE)). A repack infringes the FH1-nx authors' copyright when it does any
of these, and almost all do:

| Condition | GPL section | Typical repack |
|---|---|---|
| Ships the license text with the program | 4, 6 | no `LICENSE` in the NSP or the download |
| Provides the corresponding source code, or a written offer valid for 3 years | 6 | no source, no offer |
| Keeps the copyright and author notices and the "Based on FH1-nx" line | 4, 5, 7(b) | removed or never shown |
| Marks a modified version as modified, not as an official release | 5(a), 7(c) | sold or posted as "FH1-nx" |
| Does not use the FH1-nx name for its package | 7(e), [TRADEMARK.md](../TRADEMARK.md) | named "FH1-nx NSP" |

Under section 8, a distributor who breaks these conditions loses the license, so every copy they share is an
infringement of the authors' copyright: grounds for a takedown notice under the US DMCA, the EU's DSA notice and action,
and most hosts' own rules.

The game's files in the repack are a separate infringement of Microsoft's copyright. Only Microsoft (or its agent) can
file a copyright notice for those, but almost every host forbids pirated content in its terms, so they can still be
reported as a terms-of-service violation.

## Before sending a notice

1. **Save the evidence:** the page's URL, screenshots of the page and of the download listing (dated), and, if you can
   download it legally for this purpose, the file names and their SHA-256 (an official NRO's hash is in the release's
   `SHA256SUMS.txt`). Do not distribute what you download.
2. **Check what it breaks**, with the table above: no license, no source or offer, notices removed, the FH1-nx name.
3. **Find the host:** where the file actually is (MEGA, Google Drive, MediaFire, GitHub, a forum, a Discord server), and
   its abuse or copyright form. A site that only links to a file is reported too, but the file's host matters most.

## The notice (DMCA)

Most hosts have a web form; otherwise send an email to their designated copyright agent. The notice needs:

```
Subject: DMCA takedown notice — infringing copies of FH1-nx

1. The copyrighted work: FH1-nx, a computer program (source and official releases at
   https://github.com/KazekiKitten/fh1-nx). I am the copyright owner (or authorized to act for the owners).

2. The infringing material and where it is:
   <URL(s) of the file(s) and of the page(s) offering them>

3. Why it infringes: the material is a copy of FH1-nx distributed without the conditions of its license (GNU GPL v3):
   <for example: no license text, no source code or written offer, copyright notices removed, the program presented
   under the FH1-nx name>. Under section 8 of the license, this distributor has no license to copy or distribute
   FH1-nx. The package also contains the game files of Forza Horizon, which are not ours to license.

4. My contact information: <name>, <postal address>, <email>, <phone>.

5. I have a good faith belief that use of the material in the manner complained of is not authorized by the copyright
   owner, its agent, or the law.

6. The information in this notice is accurate, and under penalty of perjury, I am the owner, or authorized to act on
   behalf of the owner, of an exclusive right that is allegedly infringed.

Signature: <full name>        Date: <date>
```

A DMCA notice must carry the sender's real name and contact details, and the host may pass them to the uploader; a
counter-notice from the uploader can restore the file unless you start a lawsuit within 10-14 business days. Some
hosts accept notices from an agent, if you would rather not use your own name.

For the game files, add a separate report under the host's terms ("this upload contains pirated copies of a
commercial game, Forza Horizon, bundled with our software without permission").

## Going further: a lawsuit

- **Identity:** a court case is brought under your legal name, not a username.
- **US registration:** for a US work, the copyright must be registered with the US Copyright Office before a lawsuit
  for infringement can be filed; registering before the infringement (or within 3 months of first publication) also
  makes statutory damages and attorney's fees available. Registration of a computer program can be done online and
  covers each version you register.
- **Other countries** do not require registration, but proving authorship is easier with the repository's history
  (commits, release dates), which is why every contribution is signed off (see
  [CONTRIBUTING.md](../CONTRIBUTING.md)).
- **The name:** the protection [TRADEMARK.md](../TRADEMARK.md) gives the name "FH1-nx" is limited while the name is not
  a registered trademark; registering it makes misuse of the name easier to act on.

## Reporting a repack to the project

Open an issue with the link (or send it privately to the maintainer). Please do not post links to pirated files in
public channels.
