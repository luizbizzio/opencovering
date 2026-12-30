# Notice

OpenCovering, a search program for covering designs.
Copyright (C) 2026 Luiz Bizzio

This program is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the [GNU General Public License](LICENSE) for more details.

SPDX-License-Identifier: GPL-3.0-or-later

## Additional term, section 7(b) of the GNU GPL version 3

If you distribute OpenCovering or a work based on it, keep this author attribution in that material, and in the Appropriate Legal
Notices that the work displays:

> Based on OpenCovering by Luiz Bizzio, https://github.com/luizbizzio/opencovering

This term covers only the material of OpenCovering under the GPL (its programs, source files and documents) and its legal notices.
It does not cover coverings or other results found with the program, and it asks for no notice anywhere else. The source files under
the GPL point to this section in their first lines.

## Files under other terms

| Files | Licence | Source |
|---|---|---|
| `tests/verification/verify.py`, `tests/verification/check_pairs.py` | [MIT](LICENSES/MIT.txt) | First published in [covering-designs](https://github.com/luizbizzio/covering-designs) as `verification/verify.py` and `verification/check_pairs.py` (tag v1.3.0). **Both were changed here** in OpenCovering 1.0.0: `verify.py` never writes over a file with `--json` or `--canonical` (exit status 2), and `check_pairs.py` refuses impossible parameters and an empty file. Their checks are unchanged; each file says what changed. They stay under the MIT licence. The copies in covering-designs were not changed |
| `tests/data/seed_57_13.txt`, `seed_65_17.txt`, `seed_76_17.txt` | [CC BY 4.0](LICENSES/CC-BY-4.0.txt) | Coverings by Luiz Bizzio, unchanged, first published in covering-designs as `seeds/v1.1/seed_57_13.txt`, `seed_65_17.txt` and `seed_76_17.txt` (tag v1.3.0, <https://github.com/luizbizzio/covering-designs/tree/v1.3.0/seeds/v1.1>) |
| `CODE_OF_CONDUCT.md` | [CC BY 4.0](LICENSES/CC-BY-4.0.txt) | Adapted from the [Contributor Covenant](https://www.contributor-covenant.org), version 2.0, which is under CC BY 4.0; the file keeps its attribution. Changes: its contact method is filled in |

Everything else is under GPL-3.0-or-later. This includes the start generator, `starts/make_starts.py` and `starts/m2gen.py`, by Luiz
Bizzio, which are also in the release files. `m2gen.py` has no licence lines of its own: it is an unchanged copy of a file of the author's
research, and `make_starts.py` checks its SHA-256 before every use, so it cannot get them. This notice covers it.

## Runtime libraries in the release files

These notes describe the programs of the release files; nothing here changes the licence of OpenCovering.

- **Linux:** the programs use the C library of the system (glibc) as a shared library; no part of glibc is in the release files. The
  C++ library and the support library of GCC (libstdc++ and libgcc) are linked into the programs. Both are under the GNU GPL version 3
  with the GCC Runtime Library Exception 3.1, which allows that for a program compiled with GCC, under terms of its choice.
- **Windows:** the programs contain the C and C++ runtime of Microsoft Visual C++, linked in by the compiler (option `/MT`), so no
  Visual C++ package is needed. It is not under the licences of OpenCovering. The licence texts that could be read for this release
  (the runtime licence of Microsoft Visual C++ 2015–2022 and the licence of the Build Tools for Visual Studio 2022) ask for no notice in
  a program that contains the runtime; the distribution terms of the Visual Studio licence itself were not checked.

## Coverings that you find

The licence covers the program. It makes no claim on the coverings that you find with it.
If you publish one, please say that it was found with OpenCovering and cite [CITATION.cff](CITATION.cff). This is a request, not a
condition of the licence.
